/* SPDX-License-Identifier: GPL-2.0-or-later
 * DPMI 0.9 host (what the 9x VMM offers DOS extenders such as DOS/4GW,
 * CauseWay or DJGPP programs): one client in VM 1 (W32RUN and the Win32
 * programs) and one in every other DOS VM, each with a struct dpmi_host of
 * its own (docs/DOSRUN.md, "DPMI in DOS windows").
 *
 * The client runs at ring 3 in protected mode with its own LDT. Its INT n
 * instructions hit DPL-0 gates and arrive here as #GP; INT 31h is the DPMI
 * API, other interrupts go to the client's own PM handler if it set one,
 * otherwise they are reflected to real mode (V86) through the IVT and the
 * results are copied back. Hardware IRQs while the client runs are handled
 * the same way.
 *
 * Switching between the client and V86 rewrites the trap frame in place:
 * the TSS keeps 16 spare bytes above ring-3 frames for the V86 segment
 * fields, and a V86 frame is simply 16 bytes longer.
 *
 * The host's other files (dpmi.h is what they share): dpmi21.c, INT 21h
 * translation for 16-bit clients; dosrun.c, handing the machine to a DOS
 * program; p6emu.c, Pentium Pro instructions for older CPUs.
 */
#include "dpmi.h"
#include "settings.h"
#include "usb.h"
#include "kfs.h"
#include "ifs.h"
#include "bootinfo.h"
#include "../common/vendor/devices.h"
#include "../common/vendor/drivers.h"
#include "../common/vendor/files.h"
#include "../common/vendor/platform.h"
#include "../common/vendor/msgsrv.h"
#include "../common/vendor/dosstd.h"
#include "../common/vendor/process.h"
#include "../common/vendor/serial.h"

struct dpmi_host host0;
struct dpmi_host *H = &host0;
static u32 video_ldt;               /* the display driver's view of host0's LDT (dpmi_video_ldt), 0 none */

struct vm *dpmi_vm;
int dpmi_trace = -1;            /* -1: not read from the settings yet */

static u32 vxd_sel[256], vxd_off[256];  /* Set_PM_Int_Vector before a client ran */

/* npages pages from lin end at or before `end` (no 32-bit wrap: a client
 * can ask for any size) */
static int fits(u32 lin, u32 npages, u32 end)
{
    return lin <= end && npages <= (end - lin) / 4096;
}




static u16 enter_seg, enter_off, ret_seg, ret_off, raw_seg, raw_off;
/* INT 10h, then the return stub: how a DOS VM's client reaches the video
 * BIOS, so that the INT goes through v86.c as a real-mode program's does
 * (vm_int10: a mode set in a DOS window, the virtual VGA) */
static u16 i10_seg, i10_off;
/* the same for INT 16h (vm_int16): a client that waits for a key would
 * otherwise wait inside the BIOS, where no VM is switched out, and stop
 * the desktop */
static u16 i16_seg, i16_off;

/* The VBE 2.0 protected-mode interface (INT 10h AX=4F0Ah, BL=00h) for a video BIOS that says VBE 2.0 or newer but has none (QEMU's
 * SeaVGABIOS). Programs that see VBE 2.0 may take the interface for
 * granted: Warcraft II calls its SetWindow without checking 4F0Ah's answer.
 * Our table (VBE 2.0 layout: offsets of SetWindow, SetDisplayStart,
 * SetPrimaryPalette, no port and memory list) lives in the global V86 data
 * area. SetWindow and SetDisplayStart are INT 10h AX=4F05h/4F07h with the
 * caller's registers (BX, CX, DX), which the DPMI host reflects to the
 * BIOS; SetPrimaryPalette writes CX entries (blue, green, red, alignment)
 * from ES:EDI to the DAC from index DL. Our 32-bit code:
 *   SetWindow:         push eax / mov ax,4F05h / int 10h / pop eax / ret
 *   SetDisplayStart:   the same with 4F07h
 *   SetPrimaryPalette: push eax,ecx,edx,edi / mov al,dl / mov dx,3C8h /
 *     out dx,al / inc edx / movzx ecx,cx / jecxz done / next: out the
 *     bytes at es:edi+2, +1, +0 to dx / add edi,4 / loop next / done:
 *     pop edi,edx,ecx,eax / ret */
static const u8 vbe_pm[] = {
    0x08, 0x00, 0x11, 0x00, 0x1A, 0x00, 0x00, 0x00,
    0x50, 0x66, 0xB8, 0x05, 0x4F, 0xCD, 0x10, 0x58, 0xC3,             /* SetWindow */
    0x50, 0x66, 0xB8, 0x07, 0x4F, 0xCD, 0x10, 0x58, 0xC3,             /* SetDisplayStart */
    0x50, 0x51, 0x52, 0x57, 0x88, 0xD0, 0x66, 0xBA, 0xC8, 0x03, 0xEE, /* SetPrimaryPalette */
    0x42, 0x0F, 0xB7, 0xC9, 0xE3, 0x13, 0x26, 0x8A, 0x47, 0x02, 0xEE,
    0x26, 0x8A, 0x47, 0x01, 0xEE, 0x26, 0x8A, 0x07, 0xEE, 0x83, 0xC7,
    0x04, 0xE2, 0xED, 0x5F, 0x5A, 0x59, 0x58, 0xC3,
};
static uptr vbe_pm_lin;             /* 0: not made yet, 1: no room */

/* ---------------------------------------------------------------- helpers */

void set_cf(struct regs *r, int on)
{
    if (on)
        r->eflags |= EFL_CF;
    else
        r->eflags &= ~EFL_CF;
}

static void err(struct regs *r, u16 code)
{
    SET16(r->eax, code);
    set_cf(r, 1);
}

#define HI16(v) ((u32)(v) >> 16)
#define PAIR(hi, lo) ((LO16(hi) << 16) | LO16(lo))

static int d_big(u64 d) { return (d >> 54) & 1; }

u64 *sel_desc(u16 sel)
{
    if ((sel & 4) && LDT_IDX(sel) < H->ldt_n && H->ldt_used[LDT_IDX(sel)])
        return &H->ldt[LDT_IDX(sel)];
    return NULL;
}

static u16 sel_host16;              /* the same stubs page as 16-bit code */
#define NEST_STACK 0x2000
static u32 nest_lin;                /* the stack for nested execution (dpmi_nest_stack) */

/* the host's stubs, as 32-bit and as 16-bit code (with any RPL) */
static int is_host32(u32 cs) { return (cs & ~3u) == (SEL_HOSTCODE & ~3u); }
static int is_host16(u32 cs) { return sel_host16 && (cs & ~3u) == (sel_host16 & ~3u); }

static u32 sel_base(u16 sel)
{
    if (is_host32(sel) || is_host16(sel))
        return HOST_STUB_LIN;
    u64 *d = sel_desc(sel);
    return d ? desc_base(*d) : 0;
}

u32 dpmi_sel_base(u16 sel) { return sel_base(sel); }

static int sel_big(u16 sel)
{
    u64 *d = sel_desc(sel);
    return d ? d_big(*d) : 1;
}

int dpmi_ss_big(u16 sel) { return sel_big(sel); }

static int is_default(u32 vec);

/* The running host's watchpoints into the debug registers (only when
 * some host has had one: DR7 stays as it is otherwise). */
static u32 dr7_now;
static void ret_drop(void);
static void ct_trap_over(struct regs *r);
static void dr_set(u32 i, u32 a)    /* DR0-DR3 */
{
    switch (i) {
    case 0: __asm__ volatile("mov %0, %%dr0" :: "r"(a)); break;
    case 1: __asm__ volatile("mov %0, %%dr1" :: "r"(a)); break;
    case 2: __asm__ volatile("mov %0, %%dr2" :: "r"(a)); break;
    default: __asm__ volatile("mov %0, %%dr3" :: "r"(a)); break;
    }
}

static void wp_load(void)
{
    u32 d7 = 0;
    ret_drop();                     /* the scheduler's own ones (threads.inc) go first */
    for (u32 i = 0; i < 4; i++)
        if (H->wp_used[i]) {
            dr_set(i, H->wp_addr[i]);
            d7 |= 1u << (i * 2) | (u32)H->wp_rwlen[i] << (16 + i * 4);
        }
    if (d7)
        d7 |= 0x100;                /* LE: exact data breakpoints */
    if (d7 != dr7_now) {
        __asm__ volatile("mov %0, %%dr7" :: "r"(d7));
        dr7_now = d7;
    }
}

/* A debug exception (vector 1): the watchpoints that triggered are
 * recorded for INT 31h AX=0B02h. 1 if it was only a watchpoint the kernel
 * itself touched (it goes on); else the exception goes on to the program
 * as always (an execute watchpoint resumes past it, RF). */
int dpmi_debug_trap(struct regs *r)
{
    u32 d6;
    if (!dr7_now)
        return 0;
    __asm__ volatile("mov %%dr6, %0" : "=r"(d6));
    u32 hit = d6 & 0xF & (u32)(H->wp_used[0] | H->wp_used[1] << 1 | H->wp_used[2] << 2 | H->wp_used[3] << 3);
    if (!hit)
        return 0;
    H->wp_hit |= (u8)hit;
    __asm__ volatile("mov %0, %%dr6" :: "r"(d6 & ~0xFu));
    for (u32 i = 0; i < 4; i++)
        if ((hit >> i & 1) && !(H->wp_rwlen[i] & 3))
            r->eflags |= 0x10000;   /* RF: the instruction runs on return */
    if (!(r->eflags & EFL_VM) && (r->cs & 3) != 3)
        return 1;
    /* a client with no exception 1 handler and no interrupt 1
     * handler of its own: as the real-mode INT 1 (DOS's IRET), it goes on */
    return !(r->eflags & EFL_VM) && !H->exc_hsel[1] && is_default(1);
}

/* ldt_used records the allocator. Zero means the slot is free. A client
 * that another one of the same size started has a number of its own above
 * LDT_VXD: what it leaves goes when it ends, the rest of the table is the
 * outer clients'. The blocks' used byte has the same numbers. */
#define LDT_CLIENT 1
#define LDT_VXD 2
#define NEST_OWNER(n) ((u8)((n) ? LDT_VXD + (n) : LDT_CLIENT))

static int sel_owned(u32 sel, u8 own)
{
    return (sel & 4) && LDT_IDX(sel & 0xFFFF) < H->ldt_n && H->ldt_used[LDT_IDX(sel & 0xFFFF)] == own;
}

/* What the client code at r allocates next is its own: the innermost
 * client's, or an outer one's whose interrupt handler runs meanwhile. */
static void own_by(const struct regs *r)
{
    u32 i = LDT_IDX(r->cs & 0xFFFF);
    u8 o = (r->cs & 4) && i < H->ldt_n ? H->ldt_used[i] : 0;
    H->own = o && o != LDT_VXD ? o : NEST_OWNER(H->nest);
}

/* The first 16 descriptors are kept for INT 31h AX=000Dh (as DPMI 0.9
 * has it), unless all others are taken. */
#include "dpmi/ldt.inc"

static int ldt_alloc_from(u32 n, u32 first)
{
    for (u32 i = first; i < H->ldt_n && n <= H->ldt_n - i; i++) {
        u32 k = 0;
        while (k < n && !H->ldt_used[i + k])
            k++;
        if (k == n) {
            for (k = 0; k < n; k++) {
                H->ldt_used[i + k] = H->own;
                H->ldt[i + k] = seg_desc(0, 0, 0xF2, 0x4);
            }
            if (i == H->ldt_low)
                H->ldt_low += n;
            return (int)i;
        }
        i += k;
    }
    return -1;
}

static int ldt_alloc(u32 n)
{
    int i = ldt_alloc_from(n, H->ldt_low);
    if (i < 0) {                    /* a longer table, from the free ones at its end on */
        u32 end = H->ldt_n;
        while (end > H->ldt_low && !H->ldt_used[end - 1])
            end--;
        if (n <= LDT_MAX - end && ldt_grow(H, end + n))
            i = ldt_alloc_from(n, end);
    }
    return i >= 0 ? i : ldt_alloc_from(n, 1);
}

/* For VxDs: count contiguous LDT selectors with one descriptor, or with
 * specific the selector named by count; the RPL is the descriptor's DPL */
COLD u16 dpmi_vxd_ldt_alloc(u64 desc, u32 count, int specific)
{
    u16 rpl = (u16)((desc >> 45) & 3);
    if (specific) {
        u32 i = LDT_IDX(count);
        if (!(count & 4) || !i || !ldt_grow(H, i + 1) || H->ldt_used[i])
            return 0;
        H->ldt_used[i] = LDT_VXD;
        H->ldt[i] = desc;
        return (u16)(LDT_SEL(i) & ~3u) | rpl;
    }
    if (!count)
        return 0;
    int i = ldt_alloc(count);
    if (i < 0)
        return 0;
    for (u32 k = 0; k < count; k++) {
        H->ldt_used[i + k] = LDT_VXD;
        H->ldt[i + k] = desc;
    }
    return (u16)(LDT_SEL((u32)i) & ~3u) | rpl;
}

/* Free the slot and invalidate the descriptor seen by LSL and LAR. */
int dpmi_ldt_free(u16 sel)
{
    u32 i = LDT_IDX(sel);
    if (!(sel & 4) || !i || i >= H->ldt_n || !H->ldt_used[i])
        return 0;
    H->ldt_used[i] = 0;
    H->ldt[i] = 0;
    if (i >= LDT_SPECIFIC && i < H->ldt_low)
        H->ldt_low = i;
    if (H->ldt_sel && LDT_IDX(H->ldt_sel) == i)
        H->ldt_sel = 0;
    return 1;
}

/* Do not reload a released selector when returning to the client.
 * The same LDT slot can be loaded with different RPL bits. */
static int free_client_sel(struct regs *r, u16 sel)
{
    if (!dpmi_ldt_free(sel))
        return 0;
    if (!((r->ds ^ sel) & 0xFFFC)) r->ds = 0;
    if (!((r->es ^ sel) & 0xFFFC)) r->es = 0;
    if (!((r->fs ^ sel) & 0xFFFC)) r->fs = 0;
    if (!((r->gs ^ sel) & 0xFFFC)) r->gs = 0;
    return 1;
}

static u32 desc_limit(u64 d)
{
    u32 lim = (u32)((d & 0xFFFF) | ((d >> 32) & 0xF0000));
    return (d >> 55 & 1) ? (lim << 12 | 0xFFF) : lim;
}

/* _GetDescriptor / _SetDescriptor on a GDT or LDT selector */
COLD int dpmi_vxd_desc(u16 sel, u64 *d, int set)
{
    if (sel & 4) {
        u32 i = LDT_IDX(sel);
        if (!i || i >= H->ldt_n || !H->ldt_used[i])
            return 0;
        if (set) {
            H->ldt[i] = *d;
            /* a ring 3 segment on system memory: open its pages to ring 3 */
            u32 base = desc_base(*d), lim = desc_limit(*d);
            if ((*d >> 47 & 1) && ((*d >> 45) & 3) == 3 && base >= 0xC0000000u && lim < 0x400000u) {
                u32 n = mm_user_share(base, lim + 1);
                if (n)
                    kprintf("dpmi: LDT %x on system memory %x, %u pages opened to ring 3\n", sel, base, n);
            }
        } else
            *d = H->ldt[i];
        return 1;
    }
    if ((sel >> 3) < GDT_FIRST_FREE && set)
        return 0;                   /* the kernel's own selectors */
    u64 g = gdt_get(sel);
    if (!g)
        return 0;
    if (set)
        gdt_set(sel >> 3, *d);
    else
        *d = g;
    return 1;
}

/* a ring 0 data selector for the LDT itself (the "LDT selector" VMM
 * returns from _Allocate_LDT_Selector) */
u16 dpmi_ldt_alias(u32 *entries)
{
    if (!ldt_alias)
        ldt_alias = gdt_alloc(seg_desc((u32)H->ldt, H->ldt_n * 8 - 1, 0x92, 0x4));
    if (entries)
        *entries = H->ldt_n;
    return ldt_alias;
}

static u16 new_sel(u32 base, u32 limit, u8 access, u8 flags)
{
    int i = ldt_alloc(1);
    if (i < 0)
        return 0;
    if (limit > 0xFFFFF) {
        limit >>= 12;
        flags |= 0x8;
    }
    H->ldt[i] = seg_desc(base, limit, access, flags);
    return LDT_SEL((u32)i);
}

/* the same for the host's own use: it stays until the first client ends */
static u16 host_sel(u32 base, u32 limit, u8 access, u8 flags)
{
    u16 sel = new_sel(base, limit, access, flags);
    if (sel)
        H->ldt_used[LDT_IDX(sel)] = LDT_CLIENT;
    return sel;
}

/* A client may only create ring-3 code/data descriptors. */
static int desc_ok(u64 d)
{
    u8 access = (u8)(d >> 40);
    return !(access & 0x80) || ((access & 0x60) == 0x60 && (access & 0x10));
}

/* An offset register of an INT 31h. The system client is 32-bit, but a
 * 16-bit display driver in it (W16HOST) sets the 16-bit register alone and
 * leaves anything above (TGIUL95.DRV: LES DI before AX=0300h). */
static u32 rd(struct regs *r, u32 v)
{
    if (!H->cl.bits32 || (!DOSHOST && !(r->eflags & EFL_VM) && !sel_big((u16)r->cs)))
        return LO16(v);
    return v;
}

/* An offset in a 32-bit (big) or 16-bit segment, and one put into a
 * register, whose high half a 16-bit segment leaves alone */
static u32 seg_off(int big, u32 v) { return big ? v : LO16(v); }
static void set_off(u32 *reg, int big, u32 v) { *reg = big ? v : (*reg & 0xFFFF0000u) | LO16(v); }

/* The one selector for a real-mode segment (0002h): 64 KiB from seg:0 */
u16 seg_sel(u16 seg)
{
    for (u32 i = 0; i < H->nseg_cache; i++)
        if (H->seg_cache_seg[i] == seg)
            return H->seg_cache_sel[i];
    u16 sel = new_sel((u32)seg << 4, 0xFFFF, 0xF2, 0);
    if (sel && H->nseg_cache < 32) {
        H->ldt_used[LDT_IDX(sel)] = LDT_CLIENT;     /* the next one to ask gets it too */
        H->seg_cache_seg[H->nseg_cache] = seg;
        H->seg_cache_sel[H->nseg_cache++] = sel;
    }
    return sel;
}
/* The linear address of sel:off in the client. One that reaches into the
 * kernel's memory, or the VxDs' views of the VMs below the shared arena,
 * becomes an address that is never mapped: the access faults, and the
 * fault is the client's (cpu.c, dpmi_kernel_fault). */
#define BAD_PTR 0xFFC00000u
uptr sel_ptr(u16 sel, u32 off)
{
    uptr p = sel_base(sel) + off;
    return p < CLIENT_LIN_END || (p >= SHARED_LIN_BASE && p <= KBASE - 0x100) ? p : BAD_PTR;
}

u16 client_psp(void)
{
    if (boot.sda_seg)
        return peek16(((uptr)boot.sda_seg << 4) + boot.sda_off + 0x10);
    return H->cl.psp;
}

/* Keep the host state and the trap path in one translation unit. */
#include "dpmi/v86.inc"
#include "dpmi/cleanup.inc"
#include "dpmi/memory.inc"
#include "dpmi/threads.inc"
#include "dpmi/vendor.inc"
#include "dpmi/realmode.inc"
#include "dpmi/int31.inc"
#include "dpmi/hosts.inc"
#include "dpmi/callbacks.inc"
#include "dpmi/faults.inc"

/* The vendor API by function number (EAX): which part of the kernel has
 * it. Inline in both places dpmi_trap finds the call: every call of
 * KERNEL32 into the kernel comes through here. */
static inline __attribute__((always_inline)) void vendor_dispatch(struct regs *r)
{
    if (r->eax >= W98RW_AS_CREATE && r->eax < W98RW_KDRV_VERSION)
        as_vendor_call(r);
    else if (r->eax >= W98RW_KDRV_VERSION && r->eax < W98RW_FS_DRIVES)
        kdrv_vendor_call(r);
    else if (r->eax >= W98RW_FS_DRIVES && r->eax < W98RW_WDM_OPEN)
        kfs_vendor_call(r);
    else if (r->eax >= W98RW_WDM_OPEN && r->eax < W98RW_VXD_OPEN)
        ntk_vendor_call(r);
    else if (r->eax >= W98RW_VXD_OPEN && r->eax < W98RW_CM_LIMIT)
        dioc_vendor_call(r);
    else if (r->eax >= W98RW_USB_STATUS && r->eax < W98RW_KLOG_FLUSH)
        usb_vendor_call(r);
    else if (r->eax == W98RW_KLOG_FLUSH || r->eax == W98RW_KLOG_WRITE)
        klog_vendor_call(r);
    else if (r->eax >= W98RW_COM_STATUS && r->eax < W98RW_COM_LIMIT)
        com_vendor_call(r);
    else if (r->eax >= W98RW_APM_VERSION && r->eax < W98RW_GART_RESERVE)
        apm_vendor_call(r);
    else if (r->eax >= W98RW_GART_RESERVE && r->eax < W98RW_GART_LIMIT)
        gart_vendor_call(r, (int)H->cur_as);
    else if (r->eax >= W98RW_MSGSRV_REGISTER && r->eax < W98RW_MSGSRV_LIMIT)
        appy_vendor_call(r, H->ct_cur);
    else if (r->eax >= W98RW_DOSSTD_ATTACH && r->eax < W98RW_DOSSTD_LIMIT)
        dstd_vendor_call(r);
    else if (r->eax == W98RW_SUBST)
        subst_vendor_call(r);
    else if (r->eax == W98RW_FS_RANGE)
        kfs_range_call(r);
    else if (r->eax == W98RW_FS_DISK)
        kept_vendor_call(r);
    else
        registry_vendor_call(r);
}

/* EAX bit 16 (KIO_MAYWAIT, KERNEL32): the caller is at a point where
 * other threads may run (called from the program's own code): a file
 * call that has to wait for the disk may let them, and is made again
 * (kio.c) */
#define KIO_MAYWAIT 0x10000u
static void vendor_call(struct regs *r)
{
    if (!(r->eax & KIO_MAYWAIT)) {
        vendor_dispatch(r);
        return;
    }
    u32 eax = r->eax;
    r->eax &= ~KIO_MAYWAIT;
    if (!DOSHOST && vm_cur == dpmi_vm && !H->depth && !kio_ctx.kind) {
        kio_ctx.kind = KIO_THREAD;
        kio_ctx.rewind = 2;
        kio_ctx.eax = eax;
        vendor_dispatch(r);
        kio_ctx.kind = KIO_NONE;
        return;
    }
    vendor_dispatch(r);
}

/* cpu.c, before anything else is looked at: a Win32 thread that waits,
 * wakes another one or gives the CPU away. Two threads that wake each other
 * do little else. Only calls that touch no memory of the program: nothing
 * here catches a fault. 0: another call, 1: done, and the way back to the
 * program is as ever, 2: done, and the same thread goes on as it came (on
 * its flat stack): there is nothing to look at on the way. */
int dpmi_thread_call(struct regs *r)
{
    if (r->vec != 13 || r->eip != STUB_VENDOR || (r->eflags & EFL_VM) || !is_host32(r->cs) || !(r->err & 2) || !H->active || H->if_steps)
        return 0;
    switch (r->eax) {
    case W98RW_WAIT: case W98RW_WAKE: case W98RW_WAKE_AND_WAIT: case W98RW_WAKE_AND_SWITCH:
    case W98RW_YIELD: case W98RW_TAKE_TURN: {
        r->eip += 2;                /* on to the RETF */
        u32 ct = H->ct_cur;
        as_vendor_call(r);
        return ct == H->ct_cur && sel_big((u16)r->ss) ? 2 : 1;
    }
    }
    return 0;
}

static int client_trap(struct regs *r);

int dpmi_trap(struct regs *r)
{
    struct dpmi_host *h = H;
    if (!h->active)
        return 0;
    if (!h->if_steps || (r->vec == 13 && !r->err))
        return client_trap(r);      /* dos_gp goes on with the steps itself */
    u32 left = h->if_steps, cs = r->cs, eip = r->eip;
    if_steps_end(r);
    int done = client_trap(r);
    /* an INT that the kernel has done at once (INT 31h): on to the POPF */
    if (done && (r->err & 2) && H == h && h->active && !(r->eflags & EFL_VM) && r->cs == cs && r->eip == eip + 2) {
        h->if_steps = left;
        if_step(r);
    }
    return done;
}

static int client_trap(struct regs *r)
{
    if (r->vec == 13 && (r->err & 2) && r->eip == STUB_VENDOR && is_host32(r->cs)) {
        r->eip += 2;                /* the vendor API, KERNEL32's way in: first; on to the RETF */
        vendor_call(r);
        return 1;
    }
    if (r->vec == 13 && (r->err & 2) && r->eip == STUB_MSDOS && (is_host32(r->cs) || is_host16(r->cs))) {
        r->eip += 2;                /* on to the RETF */
        msdos_call(r);
        return 1;
    }
    if (r->vec == 13 && (r->err & 2)) { /* INT n hit a DPL-0 gate */
        u8 vec = (u8)(r->err >> 3);
        if (is_host16(r->cs) && r->eip == STUB_IRQ16) {
            irq16_return(r);
            return 1;
        }
        if (is_host16(r->cs) && r->eip == STUB_NEST) {
            vmm_nest_pm_return(r);  /* returns only when there was no nesting */
            return 0;
        }
        if (is_host16(r->cs) && r->eip >= STUB_PMAPI &&
            r->eip < STUB_PMAPI + MAX_PMAPI * 4 && !(r->eip & 3)) {
            u32 cs = r->cs, eip = r->eip;
            vmm_pm_api(r, (r->eip - STUB_PMAPI) / 4);
            if (r->cs == cs && r->eip == eip)
                r->eip += 2;            /* on to the 16-bit RETF */
            return 1;
        }
        if (is_host32(r->cs) &&
            (r->eip == STUB_EXCRET || (r->eip >= STUB_EXC && r->eip < STUB_EXC + N_EXC * 4 && !(r->eip & 3)))) {
            dpmi_exc_back(r, r->eip != STUB_EXCRET, (r->eip - STUB_EXC) / 4);
            if (DOSHOST)
                vm_deliver_pending(r);
            return 1;
        }
        if (is_host32(r->cs) && UPCALLS &&
            (r->eip == STUB_IRQRET || r->eip == STUB_UPRET || r->eip == STUB_CBRET)) {
            if (r->eip == STUB_IRQRET)
                irq_return(r);
            else if (r->eip == STUB_CBRET && H->nup && H->up_mouse[H->nup - 1]) {
                up_leave(r);        /* the mouse handler's RETF: the driver's far call returns */
                v86_retf(r);
            } else if (r->eip == STUB_CBRET && H->nup)
                rmcb_back(r);
            else if (H->nup)
                up_leave(r);
            else
                client_terminate(r, 0xFF);
            if (DOSHOST)
                vm_deliver_pending(r);
            return 1;
        }
        if (is_host32(r->cs)) {
            if (r->eip >= STUB_PMCB && r->eip < STUB_PMCB + MAX_PMCB * 4 && !(r->eip & 3)) {
                u32 cs = r->cs, eip = r->eip;
                vmm_pm_callback(r, (r->eip - STUB_PMCB) / 4);
                if (r->cs == cs && r->eip == eip)
                    r->eip += 2;        /* on to the RETF */
                return 1;
            }
            if (r->eip == STUB_RAW) {   /* raw switch to real mode */
                go_v86(r, (u16)r->esi, (u16)r->edi, (u16)r->edx, (u16)r->ebx,
                       (u16)r->eax, (u16)r->ecx);
                return 1;
            }
            /* default vector stub: the client chained to us */
            u32 n = r->eip / 4;
            if (n == 0x31 && r->eip == 0x31 * 4) {
                /* INT 31h chained to (Borland's RTM hooks it and passes
                 * on what it does not handle): the DPMI services, then
                 * back to the caller through its IRET frame */
                /* a call that waits for DOS waits here, at the stub (int31
                 * would rewind to an INT 31h that is not there) */
                if (int31_waits(r, 0))
                    return 1;
                pm_pop_iret(r, 0);
                int31(r);
                return 1;
            }
            if (n == 0x21 && vm_dos_gate(r, 0))
                return 1;
            if ((n == 0x21 && xl_call(r, 1)) || (n == 0x33 && mouse_call(r, 1)))
                return 1;
            if (n == 0x21 ? !reflect21(r, psp_call(r) ? done_stub_psp : done_stub) : !reflect_int(r, (u8)n, done_stub))
                client_terminate(r, 0xFF);
            return 1;
        }
        if (dpmi_trace < 0)            /* W98RW_DPMITRACE: every INT a client makes */
            dpmi_trace = vmm_flag("W98RW_DPMITRACE");
        if (dpmi_trace > 0 && vec != 0x31 && !(vec == 0x2F && LO16(r->eax) == 0x1680))   /* not the idle call */
            kprintf("dpmi: INT %x ax=%x bx=%x cx=%x dx=%x es:di=%x:%x at %x:%x%s\n", vec, LO16(r->eax), LO16(r->ebx), LO16(r->ecx), LO16(r->edx),
                    LO16(r->es), LO16(r->edi), LO16(r->cs), r->eip, DOSHOST ? " (DOS VM)" : "");
        if (vec == 0x21 && is_default(0x21) && vm_dos_gate(r, 0))
            return 1;
        /* INT n is two bytes; only INT3 (CCh) and INTO (CEh) are one */
        r->eip += (vec == 3 || vec == 4) && peek8(sel_ptr((u16)r->cs, r->eip)) != 0xCD ? 1 : 2;
        /* INT 3 in a Win32 program's 32-bit code that hooked no vector 3
         * of its own: the breakpoint exception, as Windows 98 raises it,
         * EIP past the instruction (KERNEL32's dispatcher, a debugger) */
        if (vec == 3 && is_default(3) && H->exc_eip && sel_big((u16)r->cs) && exc_push(r, 3))
            return 1;
        if (vec == 0x31) {
            int31(r);
            return 1;
        }
        if (vec == 0x2F && ((r->eax >> 8) & 0xFF) == 0xD9) {
            vm_api_pm(r, sel_base((u16)r->es), sel_base((u16)r->ds));
            return 1;
        }
        if (vec == 0x2F && LO16(r->eax) == 0x168A && vendor_entry(r))
            return 1;
        if (vec == 0x2F && LO16(r->eax) == 0x1684) {   /* a VxD's PM API entry */
            const char *name = !LO16(r->ebx) && ((u16)r->es & 0xFFFC) ?
                (const char *)(sel_base((u16)r->es) + (sel_big((u16)r->cs) ? r->edi : LO16(r->edi))) : NULL;
            int i = vmm_pm_api_slot(LO16(r->ebx), name);
            if (dpmi_trace > 0)
                kprintf("dpmi: PM API entry of VxD %x: %s\n", LO16(r->ebx), i >= 0 ? "yes" : "none");
            r->es = i >= 0 && sel_host16 ? sel_host16 : 0;
            SET16(r->edi, i >= 0 && sel_host16 ? STUB_PMAPI + (u32)i * 4 : 0);
            return 1;
        }
        /* Windows' version to the system VM's Windows code (16-bit
         * drivers, Win32 programs): 4.10 in enhanced mode, as on Windows
         * 98. ES1688.DRV's LibMain gives up without it. Its DOS programs
         * still see plain DOS (vm.c). */
        if (vec == 0x2F && !DOSHOST && vm_win_version(r))
            return 1;
        /* Virtual DMA Services to the system VM's Windows code, as
         * VDMAD gives them on Windows 98 (ES1688.DRV asks for them) */
        if (vec == 0x4B && !DOSHOST && ((r->eax >> 8) & 0xFF) == 0x81 &&
            vds_call(r, sel_base((u16)r->es) + (sel_big((u16)r->cs) ? r->edi : LO16(r->edi)), sel_base)) {
            if (dpmi_trace > 0)
                kprintf("dpmi:  -> VDS ax=%x bx=%x cx=%x dx=%x si=%x di=%x cf=%u\n", LO16(r->eax), LO16(r->ebx),
                        LO16(r->ecx), LO16(r->edx), LO16(r->esi), LO16(r->edi), r->eflags & 1);
            return 1;
        }
        if (vec == 0x2F && LO16(r->eax) == 0x1683) {   /* current VM id */
            SET16(r->ebx, DOSHOST ? H->vm->id : dpmi_vm ? dpmi_vm->id : 1);
            return 1;
        }
        if (vec == 0x2F && DOSHOST && vm_int2f_pm(r))  /* critical section, titles */
            return 1;
        /* the client's own start-up code (the DOS extender's) keeps DOS */
        if (vec == 0x21 && H->as_tab[H->cur_as].i21_sel && !sel_big((u16)r->cs) &&
            ((u16)r->cs | 3) != (H->cl.cs0 | 3)) {
            pm_push_int(r, H->as_tab[H->cur_as].i21_sel, H->as_tab[H->cur_as].i21_off);
            return 1;
        }
        /* A display driver's 16-bit hook of INT 2Fh or 10h addresses its stack with
         * SP and BP. It is for Win16 code: a Win32 program's own calls, on
         * its flat stack, go past it (win16-display.md). */
        int past = win16_vec(vec) && !DOSHOST && sel_big((u16)r->cs) && !sel_big(H->pmvec_sel[vec]);
        if (!is_default(vec) && !past) {
            int narrow = win16_mux(r, vec) && !sel_big((u16)r->cs);
            pm_push_frame(r, H->pmvec_sel[vec], H->pmvec_off[vec], H->cl.bits32 && !narrow);
            return 1;
        }
        /* DPMI: in protected mode INT 21h AH=25h/35h set and get the
         * protected mode vectors (display drivers hook INT 2Fh so) */
        if (vec == 0x21 && ((r->eax >> 8) & 0xFF) == 0x25) {
            H->pmvec_sel[r->eax & 0xFF] = LO16(r->ds) | 3;
            H->pmvec_off[r->eax & 0xFF] = sel_big((u16)r->ds) ? r->edx : LO16(r->edx);
            return 1;
        }
        if (vec == 0x21 && ((r->eax >> 8) & 0xFF) == 0x35) {
            r->es = H->pmvec_sel[r->eax & 0xFF];
            r->ebx = sel_big((u16)r->cs) || (DOSHOST && H->cl.bits32) ? H->pmvec_off[r->eax & 0xFF] : (r->ebx & 0xFFFF0000u) | LO16(H->pmvec_off[r->eax & 0xFF]);
            return 1;
        }
        if (vec == 0x21 && ((r->eax >> 8) & 0xFF) == 0x4C) {
            client_terminate(r, (u8)r->eax);
            return 1;
        }
        if ((vec == 0x21 && xl_call(r, 0)) || (vec == 0x33 && mouse_call(r, 0)))
            return 1;
        if (vec == 0x21 ? !reflect21(r, psp_call(r) ? done_psp : done_int) : !reflect_int(r, vec, done_int))
            client_terminate(r, 0xFF);
        return 1;
    }
    if (r->vec == 6 && p6_emulation() && emulate_cmov(r))
        return 1;
    if (DOSHOST && r->vec == 13 && !r->err && dos_gp(r))
        return 1;
    if_steps_end(r);
    if (r->vec == 13 && peek8(sel_ptr((u16)r->cs, r->eip)) == 0xF4) {
        r->eip++;                   /* HLT: idle */
        vm_yield(r);
        return 1;
    }
    if (vmm_fault(r, FAULT_PM))
        return 1;                   /* a VxD's Hook_PM_Fault handler */
    fault_addr = read_cr2();
    client_fault(r);
    return 1;
}

/* A page fault of kernel code at keip that worked for the client (r: the
 * client's frame, as it was when the work stopped): a bad pointer or
 * stack of the client. The client gets the fault. */
void dpmi_kernel_fault(struct regs *r, u32 cr2, u32 err, u32 keip)
{
    u32 vec = r->vec;
    kprintf("dpmi: bad client memory at %p (%s by the host at %p, for the client at %x:%p)\n",
            cr2, (err & 2) ? "written" : "read", keip, r->cs, r->eip);
    r->vec = 14;
    r->err = (err & 3) | 4;
    fault_addr = cr2;
    by_kernel = 1;
    client_fault(r);
    by_kernel = 0;
    /* a hardware interrupt that was on its way to the client's handler
     * still has to be answered (its EOI): by the real-mode handler, now
     * that the client has ended. The keyboard's was answered in vm.c. */
    if (vec >= IRQ_BASE && vec < IRQ_BASE + 16 && vec != IRQ_BASE + 1 && (r->eflags & EFL_VM))
        v86_reflect(r, vpic_vector(vec - IRQ_BASE));
}

/* --------------------------------------------- entering protected mode */

static COLD void enter_pm(struct regs *r)
{
    /* A DOS VM's program gets a host. A program that a client started
     * shares it when it is of the same size (client_push), and gets
     * another one otherwise (host_new). In the system VM a program
     * KERNEL32 started gets the machine (dosrun_out), others are refused. */
    int nested = DOSHOST && H->active && H->cl.bits32 == (int)(r->eax & 1);
    if (nested && !client_push()) {
        set_cf(r, 1);
        v86_retf(r);
        return;
    }
    if (!nested && vm_cur->id != 1 && (!vm_cur->dh || (vm_cur->dh == H && H->active && H->depth)) && !host_new(vm_cur)) {
        kprintf("dpmi: no memory for VM %u's host\n", vm_cur->id);
        set_cf(r, 1);
        v86_retf(r);
        return;
    }
    if (!nested && H->active && (DOSHOST || !dosrun_out(r))) {
        set_cf(r, 1);
        v86_retf(r);
        return;
    }
    uptr st = (uptr)r->ss << 4;
    u16 sp = (u16)r->esp;
    H->cl.rm_ip = peek16(st + sp);
    H->cl.rm_cs = peek16(st + (u16)(sp + 2));
    H->cl.rm_ss = (u16)r->ss;
    H->cl.rm_sp = (u16)(sp + 4);
    H->cl.bits32 = r->eax & 1;
    H->cl.privseg = (u16)r->v86_es;
    H->cl.psp = client_psp();
    H->cl.env_seg = peek16(((uptr)H->cl.psp << 4) + 0x2C);

    H->own = NEST_OWNER(H->nest);
    for (u32 v = 0; !nested && v < 256; v++) {
        H->pmvec_sel[v] = vxd_sel[v] ? vxd_sel[v] : SEL_HOSTCODE;
        H->pmvec_off[v] = vxd_sel[v] ? vxd_off[v] : v * 4;
    }
    u16 cs = new_sel((u32)H->cl.rm_cs << 4, 0xFFFF, 0xFA, 0);
    H->cl.cs0 = cs;
    /* A 32-bit client's DS, SS and ES have the B bit, as on Windows 98:
     * DOS/4GW reads a program's INT 21h AH=25h by the B bit of its DS, and
     * lost a vector set with DS = the PSP (the start of GLIDE2X.OVL). */
    u8 big = H->cl.bits32 ? 0x4 : 0;
    u16 ds = new_sel((u32)r->v86_ds << 4, 0xFFFF, 0xF2, big);
    u16 ss = r->ss == r->v86_ds ? ds : new_sel((u32)r->ss << 4, 0xFFFF, 0xF2, big);
    u16 es = new_sel((u32)H->cl.psp << 4, 0xFF, 0xF2, big);
    H->cl.env_sel = H->cl.env_seg ? new_sel((u32)H->cl.env_seg << 4, 0xFFFF, 0xF2, big) : 0;
    if (H->cl.env_sel)
        poke16(((uptr)H->cl.psp << 4) + 0x2C, H->cl.env_sel);
    H->active = 1;
    if (!DOSHOST)
        dpmi_vm = vm_cur;
    if (nested) {
        H->vif = (r->eflags & EFL_IF) != 0;
    } else {
        ct_reset();                 /* the client is thread 0, and it runs */
    }
    if (UPCALLS && !nested) {
        /* the locked stack for interrupts and callbacks from real mode */
        u32 lin;
        H->vif = (r->eflags & EFL_IF) != 0;
        H->nup = H->nirqf = 0;
        if (mem_alloc(UP_STACK, &lin))
            H->up_sel = new_sel(lin, UP_STACK - 1, 0xF2, H->cl.bits32 ? 0x4 : 0);
        /* and for a client's exception handlers (DPMI 0.9: they run on a
         * locked stack of the host's, as on Windows 98). Borland's RTM writes
         * below the faulting SS:SP from its handler (a far call to its segment
         * loader); on the client's own stack that overwrote the frame.
         * DOS/4GW's handler is 16-bit code and finds the frame with BP: on
         * the program's flat stack it faulted for ever and never printed its
         * report. The Win32 programs' keep their stack. */
        if ((!H->cl.bits32 || DOSHOST) && mem_alloc(UP_STACK, &lin))
            H->exc_sel = new_sel(lin, UP_STACK - 1, 0xF2, big);
    }
    kprintf("dpmi: %u-bit client, PSP %x, VM %u, entering protected mode%s\n",
            H->cl.bits32 ? 32 : 16, H->cl.psp, vm_cur->id, nested ? ", nested" : "");
    vm_vcpi_dpmi();
    vmm_pm_app(1, H->cl.bits32);

    /* The frame came from V86; turn it into a ring-3 protected-mode frame. */
    r->eflags = pm_fl((r->eflags & 0x0CD5u & ~EFL_CF) | EFL_IF | 2);
    r->cs = cs;
    r->eip = H->cl.rm_ip;
    r->ss = ss;
    r->esp = H->cl.rm_sp;
    r->ds = ds;
    r->es = es;
    r->fs = 0;
    r->gs = 0;
}

/* Raw switch real -> protected mode: AX=DS, CX=ES, DX=SS, (E)BX=(E)SP,
 * SI=CS, (E)DI=(E)IP, all selectors. */
static COLD void raw_to_pm(struct regs *r)
{
    if (!H->active || !sel_desc((u16)r->esi) || !sel_desc((u16)r->edx)) {
        kprintf("dpmi: bad raw switch to protected mode\n");
        v86_retf(r);
        return;
    }
    if (DOSHOST)
        H->vif = (r->eflags & EFL_IF) != 0;
    r->eflags = pm_fl((r->eflags & 0x0ED5u) | 2);
    r->ds = LO16(r->eax) | 3;
    r->es = LO16(r->ecx) | 3;
    r->ss = LO16(r->edx) | 3;
    r->esp = sel_big((u16)r->ss) ? r->ebx : LO16(r->ebx);
    r->cs = LO16(r->esi) | 3;
    r->eip = rd(r, r->edi);
    r->fs = r->gs = 0;
}

/* INT n from V86 code while a client exists: notice its exit from real mode. */
void dpmi_v86_int(struct regs *r, u8 vec)
{
    if (H->active && (DOSHOST || vm_cur == dpmi_vm) && vec == 0x21 && ((r->eax >> 8) & 0xFF) == 0x4C &&
        client_psp() == H->cl.psp) {
        kprintf("dpmi: client exits from real mode with code %u\n", r->eax & 0xFF);
        cleanup();
        host_end();
    }
}

/* A real-mode vector as it was before the client hooked it (for a VM
 * created from the client's real-mode code: it must not call back into
 * the client). */
int dpmi_rm_vector_orig(u8 v, u16 *seg, u16 *off)
{
    if (!H->active || !H->rmvec_saved[v])
        return 0;
    *seg = H->rmvec_orig[v][0];
    *off = H->rmvec_orig[v][1];
    return 1;
}

/* VM v (the running one) ends: its client and host go with it */
void dpmi_vm_exit(struct vm *v)
{
    while (v->dh && v->dh == H) {   /* nested clients too, innermost first */
        if (H->active)
            cleanup();
        host_end();
    }
}

int dpmi_int2f(struct regs *r)
{
    /* The system VM's client runs with IOPL 3 and programs DMA and the PIT
     * directly; a DOS VM's runs with IOPL 0 on its virtual devices, as its
     * V86 code does (W98RW_VMDPMI=OFF: no DPMI in DOS VMs). */
    if (LO16(r->eax) != 0x1687)
        return 0;
    if (vm_cur->id != 1 && setting_is_off(vmm_getenv("W98RW_VMDPMI")))
        return 0;
    SET16(r->eax, 0);
    SET16(r->ebx, 1);                   /* 32-bit programs supported */
    r->ecx = (r->ecx & ~0xFFu) | (boot.has_cpuid ? ((boot.cpu_sig >> 8) & 0xF) : 4);
    SET16(r->edx, 0x005A);              /* version 0.90 */
    SET16(r->esi, PRIV_PARAS);
    r->v86_es = enter_seg;
    SET16(r->edi, enter_off);
    v86_iret(r);
    return 1;
}

/* The 16-bit ring-3 stack on which VxDs run the client's protected-mode
 * code nested (Begin_Nest_Exec): a selector for the current client and
 * the top of the stack; 0 if there is none. */
COLD u16 dpmi_nest_stack(u32 *top)
{
    if (!H->active)
        return 0;
    if (!nest_lin) {
        u32 f = frame_alloc_contig(NEST_STACK / 4096);
        if (!f)
            return 0;
        nest_lin = (u32)P2V(f);
        mm_user_range(nest_lin, NEST_STACK);
    }
    if (!H->nest_sel)
        H->nest_sel = host_sel(nest_lin, NEST_STACK - 1, 0xF2, 0);
    *top = NEST_STACK - 16;
    return H->nest_sel;
}

/* where the nested code's far return goes: the STUB_NEST stub, 16-bit */
u16 dpmi_nest_ret(u32 *off)
{
    *off = STUB_NEST;
    return sel_host16;
}

INIT void dpmi_init(void)
{
    if (!host_reset(&host0))
        panic("dpmi: no memory for the host's tables");
    if (boot.testmode) {
        u32 lin;
        int h = mem_alloc_at(3 * 4096, SHARED_DYN_BASE + 0x400000 - 4096, 1, &lin);
        if (!h || !dpmi_video_selftest(lin))
            panic("dpmi: display page selftest failed");
        if (!video_ldt_selftest())
            panic("dpmi: display LDT selftest failed");
        mem_free(h - 1);
    }
    u32 f = frame_must();
    u8 *p = P2V(f);
    for (u32 v = 0; v < 256; v++) {     /* default PM vectors: INT 30h -> #GP */
        p[v * 4] = 0xCD;
        p[v * 4 + 1] = 0x30;
        p[v * 4 + 2] = 0x90;
        p[v * 4 + 3] = 0x90;
    }
    p[STUB_RETF] = 0xCB;
    p[STUB_RAW] = 0xCD;
    p[STUB_RAW + 1] = 0x30;
    p[STUB_NEST] = 0xCD;
    p[STUB_NEST + 1] = 0x30;
    p[STUB_IRQ16] = 0xCD;
    p[STUB_IRQ16 + 1] = 0x30;
    p[STUB_CBRET] = p[STUB_UPRET] = p[STUB_IRQRET] = 0xCD;
    p[STUB_CBRET + 1] = p[STUB_UPRET + 1] = p[STUB_IRQRET + 1] = 0x30;
    p[STUB_VENDOR] = 0xCD;
    p[STUB_VENDOR + 1] = 0x30;
    p[STUB_VENDOR + 2] = 0xCB;
    p[STUB_MSDOS] = 0xCD;
    p[STUB_MSDOS + 1] = 0x30;
    p[STUB_MSDOS + 2] = 0xCB;
    p[STUB_EXCRET] = 0xCD;
    p[STUB_EXCRET + 1] = 0x30;
    for (u32 i = 0; i < N_EXC; i++) {
        p[STUB_EXC + i * 4] = 0xCD;
        p[STUB_EXC + i * 4 + 1] = 0x30;
    }
    for (u32 i = 0; i < MAX_PMCB; i++) {
        p[STUB_PMCB + i * 4] = 0xCD;
        p[STUB_PMCB + i * 4 + 1] = 0x30;
        p[STUB_PMCB + i * 4 + 2] = 0xCB;
        p[STUB_PMCB + i * 4 + 3] = 0x90;
    }
    for (u32 i = 0; i < MAX_PMAPI; i++) {
        p[STUB_PMAPI + i * 4] = 0xCD;
        p[STUB_PMAPI + i * 4 + 1] = 0x30;
        p[STUB_PMAPI + i * 4 + 2] = 0xCB;
        p[STUB_PMAPI + i * 4 + 3] = 0x90;
    }
    mm_map_user(HOST_STUB_LIN, f, 0);
    sel_host16 = gdt_alloc(seg_desc(HOST_STUB_LIN, 0xFFF, 0xFA, 0));
    gdt_set(SEL_HOSTCODE >> 3, seg_desc(HOST_STUB_LIN, 0xFFF, 0xFA, 0x4));
    ldt_load();
    v86_callback_alloc(enter_pm, &enter_seg, &enter_off);
    v86_callback_alloc(rm_return, &ret_seg, &ret_off);
    v86_callback_alloc(raw_to_pm, &raw_seg, &raw_off);
    if (!v86_int_stub(0x10, rm_return, &i10_seg, &i10_off))
        i10_seg = 0;
    if (!v86_int_stub(0x16, rm_return, &i16_seg, &i16_off))
        i16_seg = 0;
    /* real-mode callbacks of DOS VMs' clients (0303h): consecutive stubs */
    for (u16 seg, off; n_rmcb < MAX_RMCB && v86_callback_try(rmcb_hit, &seg, &off); n_rmcb++) {
        if (!n_rmcb) {
            rmcb_seg = seg;
            rmcb_off0 = off;
        }
    }
    kprintf("dpmi: DPMI 0.9 host ready, entry %x:%x\n", enter_seg, enter_off);
}

/* Protected-mode address of VxD callback stub i (Allocate_PM_Call_Back). */
int dpmi_pm_callback_addr(u32 i, u16 *sel, u32 *off)
{
    if (i >= MAX_PMCB)
        return 0;
    *sel = SEL_HOSTCODE;
    *off = STUB_PMCB + i * 4;
    return 1;
}

/* Get/Set_PM_Int_Vector for VxDs: the running client's vector, or the one
 * every client starts with. */
void dpmi_get_pm_vec(u8 v, u16 *sel, u32 *off)
{
    if (H->active) {
        *sel = (u16)H->pmvec_sel[v];
        *off = H->pmvec_off[v];
    } else {
        *sel = (u16)(vxd_sel[v] ? vxd_sel[v] : SEL_HOSTCODE);
        *off = vxd_sel[v] ? vxd_off[v] : v * 4u;
    }
}

void dpmi_set_pm_vec(u8 v, u16 sel, u32 off)
{
    if (H->active) {
        H->pmvec_sel[v] = sel;
        H->pmvec_off[v] = off;
    } else {
        vxd_sel[v] = sel;
        vxd_off[v] = off;
    }
}

/* ------------------------------------------------ the null-pointer page
 * Windows 98 keeps 0-FFFh from Win32 programs: a read, write or call
 * through a null pointer is an access violation there. Here that page
 * is VM 1's first page, the real-mode interrupt vectors and the BIOS
 * data: left open, a call through a null pointer runs the vectors as
 * code (each 00 00 adds AL to the byte EAX points at), and a later DOS
 * call of any program ends in a V86 page fault. So while the Win32
 * client (KERNEL32's, the one with an exception dispatcher) runs in
 * protected mode, the page's entry has no user bit; V86 code, DOS VMs
 * and other DPMI programs get it back as they run.
 *
 * Code of the system DLLs (in the shared arena) and 16-bit modules
 * (Win16 programs, __0040H, display drivers' USE32 segments too) may
 * still read the BIOS data, as on Windows 98:
 * their fault opens the page for one instruction (the trap flag), and
 * the single-step trap closes it again. */
static u8 null_step, null_step_tf;  /* one instruction with the page open; the TF it had */
static u32 null_step_ct;            /* of this thread */

static int null_guarded(const struct regs *r)
{
    return H == &host0 && H->active && H->exc_eip && !(r->eflags & EFL_VM) && (r->cs & 3) == 3;
}

static void null_set(int shut)
{
    /* the entry of the address space running now: VMs and clients have
     * their own page tables, so the entry is looked at, not a flag */
    u32 *pte = mm_pte_ptr(0);
    if (!pte || !(*pte & 1))
        return;
    u32 v = shut ? *pte & ~4u : *pte | 4u;
    if (v != *pte) {
        *pte = v;
        invlpg(0);
    }
}

/* cpu.c, on every way back to ring 3 or V86 */
void dpmi_null_exit(const struct regs *r)
{
    int shut = null_guarded(r) && !(null_step && null_step_ct == H->ct_cur);
    null_set(shut);
}

/* cpu.c: a page fault at cr2. 1: it was the closed page and the access
 * may go on; 0: an ordinary fault (an access violation of the program). */
int dpmi_null_fault(struct regs *r, u32 cr2)
{
    if (cr2 >= 0x1000 || !(r->err & 1))
        return 0;
    u32 *pte = mm_pte_ptr(0);
    if (!pte || (*pte & 5) != 1)
        return 0;                   /* not the closed page: an ordinary fault */
    if (!null_guarded(r)) {
        null_set(0);                /* V86 or another client: it is theirs */
        return 1;
    }
    /* Win32 code runs in the flat code segment; a USE32 segment of a
     * 16-bit module is not the program's (ATI2DRAE.DRV reads there
     * through a selector with base 0 while it sets a mode) */
    int flat32 = sel_big((u16)r->cs) && !sel_base((u16)r->cs);
    if (r->eip < SHARED_LIN_BASE && flat32)
        return 0;                   /* the program's own 32-bit code: Windows 98's fault */
    /* a system DLL writing the interrupt vectors: a null pointer the
     * program passed in (a structure filled at address 0); Windows 98
     * faults there too, and VM 1 would run the garbage */
    if ((r->err & 2) && cr2 < 0x400 && flat32)
        return 0;
    if (!(null_step && null_step_ct == H->ct_cur)) {
        null_step = 1;
        null_step_ct = H->ct_cur;
        null_step_tf = (r->eflags & EFL_TF) != 0;
    }
    r->eflags |= EFL_TF;
    null_set(0);
    return 1;
}

/* cpu.c: a debug trap of the client. 1: the end of such an instruction. */
COLD int dpmi_null_step(struct regs *r)
{
    if (!null_step || null_step_ct != H->ct_cur || !null_guarded(r))
        return 0;
    null_step = 0;
    if (!null_step_tf) {
        u32 d6;
        r->eflags &= ~EFL_TF;
        /* BS stays set until it is cleared: the next breakpoint would look
         * like a step of the program's own (dpmi_ret_trap) */
        __asm__ volatile("mov %%dr6, %0" : "=r"(d6));
        __asm__ volatile("mov %0, %%dr6" :: "r"(d6 & ~0x4000u));
    }
    null_set(1);
    if (null_step_tf)
        return 0;                   /* the program's own single step goes on to it */
    /* a program that polls GetKeyState spends most of its time in these two
     * traps, where no tick can end its quantum */
    ct_trap_over(r);
    return 1;
}
