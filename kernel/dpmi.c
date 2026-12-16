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
#include "usb.h"
#include "kfs.h"
#include "bootinfo.h"

/* The system LDT occupies the first two pages, with no other data on them. */
struct dpmi_host host0 __attribute__((aligned(4096)));
_Static_assert(__builtin_offsetof(struct dpmi_host, ldt) == 0 && sizeof host0.ldt % 4096 == 0,
               "the display LDT view must cover only whole descriptor pages");
struct dpmi_host *H = &host0;
static u32 video_ldt;

struct vm *dpmi_vm;
int dpmi_trace = 0;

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
    r->eax = (r->eax & 0xFFFF0000u) | code;
    set_cf(r, 1);
}

#define HI16(v) ((u32)(v) >> 16)
#define PAIR(hi, lo) ((LO16(hi) << 16) | LO16(lo))

static int d_big(u64 d) { return (d >> 54) & 1; }

u64 *sel_desc(u16 sel)
{
    if ((sel & 4) && LDT_IDX(sel) < LDT_ENTRIES && H->ldt_used[LDT_IDX(sel)])
        return &H->ldt[LDT_IDX(sel)];
    return NULL;
}

static u16 sel_host16;              /* the same stubs page as 16-bit code */
#define NEST_STACK 0x2000
static u32 nest_lin;                /* the stack for nested execution (dpmi_nest_stack) */

static u32 sel_base(u16 sel)
{
    if ((sel & ~3) == (SEL_HOSTCODE & ~3) || (sel_host16 && (sel & ~3) == (sel_host16 & ~3)))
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
static void wp_load(void)
{
    u32 d7 = 0;
    for (u32 i = 0; i < 4; i++)
        if (H->wp_used[i]) {
            u32 a = H->wp_addr[i];
            switch (i) {
            case 0: __asm__ volatile("mov %0, %%dr0" :: "r"(a)); break;
            case 1: __asm__ volatile("mov %0, %%dr1" :: "r"(a)); break;
            case 2: __asm__ volatile("mov %0, %%dr2" :: "r"(a)); break;
            default: __asm__ volatile("mov %0, %%dr3" :: "r"(a)); break;
            }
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

/* ldt_used records the allocator. Zero means the slot is free. */
#define LDT_CLIENT 1
#define LDT_VXD 2

/* The first 16 descriptors are kept for INT 31h AX=000Dh (as DPMI 0.9
 * has it), unless all others are taken. */
#define LDT_SPECIFIC 16
static int ldt_alloc_from(u32 n, u32 first)
{
    for (u32 i = first; i + n <= LDT_ENTRIES; i++) {
        u32 k = 0;
        while (k < n && !H->ldt_used[i + k])
            k++;
        if (k == n) {
            for (k = 0; k < n; k++) {
                H->ldt_used[i + k] = LDT_CLIENT;
                H->ldt[i + k] = seg_desc(0, 0, 0xF2, 0x4);
            }
            return (int)i;
        }
        i += k;
    }
    return -1;
}

static int ldt_alloc(u32 n)
{
    int i = ldt_alloc_from(n, LDT_SPECIFIC);
    return i >= 0 ? i : ldt_alloc_from(n, 1);
}

/* For VxDs: count contiguous LDT selectors with one descriptor, or with
 * specific the selector named by count; the RPL is the descriptor's DPL */
u16 dpmi_vxd_ldt_alloc(u64 desc, u32 count, int specific)
{
    u16 rpl = (u16)((desc >> 45) & 3);
    if (specific) {
        u32 i = LDT_IDX(count);
        if (!(count & 4) || !i || i >= LDT_ENTRIES || H->ldt_used[i])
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
    if (!(sel & 4) || !i || i >= LDT_ENTRIES || !H->ldt_used[i])
        return 0;
    H->ldt_used[i] = 0;
    H->ldt[i] = 0;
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
int dpmi_vxd_desc(u16 sel, u64 *d, int set)
{
    if (sel & 4) {
        u32 i = LDT_IDX(sel);
        if (!i || i >= LDT_ENTRIES || !H->ldt_used[i])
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
    static u16 alias;
    if (!alias)
        alias = gdt_alloc(seg_desc((u32)H->ldt, sizeof H->ldt - 1, 0x92, 0x4));
    if (entries)
        *entries = LDT_ENTRIES;
    return alias;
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

/* A client may only create ring-3 code/data descriptors. */
static int desc_ok(u64 d)
{
    u8 access = (u8)(d >> 40);
    return !(access & 0x80) || ((access & 0x60) == 0x60 && (access & 0x10));
}

static u32 rd(struct regs *r, u32 v) { (void)r; return H->cl.bits32 ? v : LO16(v); }

/* The one selector for a real-mode segment (0002h): 64 KiB from seg:0 */
u16 seg_sel(u16 seg)
{
    for (u32 i = 0; i < H->nseg_cache; i++)
        if (H->seg_cache_seg[i] == seg)
            return H->seg_cache_sel[i];
    u16 sel = new_sel((u32)seg << 4, 0xFFFF, 0xF2, 0);
    if (sel && H->nseg_cache < 32) {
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

/* --------------------------------------------- client <-> V86 switching */

static void go_v86(struct regs *r, u16 cs, u16 ip, u16 ss, u16 sp, u16 ds, u16 es)
{
    r->eflags = (r->eflags & 0x0CD5u) | EFL_VM | EFL_IOPL3 | 2;
    r->cs = cs;
    r->eip = ip;
    r->ss = ss;
    r->esp = sp;
    r->v86_ds = ds;
    r->v86_es = es;
    r->v86_fs = 0;
    r->v86_gs = 0;
    r->ds = r->es = r->fs = r->gs = 0;
}

static void v86_push16(struct regs *r, u16 v)
{
    u16 sp = (u16)(r->esp - 2);
    poke16(((uptr)r->ss << 4) + sp, v);
    r->esp = (r->esp & 0xFFFF0000u) | sp;
}

/* A V86 frame for running real mode code on behalf of the protected mode
 * client (a VxD's Exec_Int while the client is in protected mode): the
 * client's private stack below the levels in use. 0 if there is none. */
int dpmi_v86_frame(struct regs *v)
{
    if (!H->cl.privseg || H->depth >= MAX_DEPTH)
        return 0;
    memset(v, 0, sizeof *v);
    v->eflags = EFL_IF;
    go_v86(v, 0, 0, H->cl.privseg, (u16)(PRIV_PARAS * 16 - H->depth * 0x100), H->cl.privseg, H->cl.privseg);
    return 1;
}

/* Saves the client state and continues in V86 at cs:ip with an IRET (or,
 * if far, RETF) frame that leads back to our return stub. */
int to_rm(struct regs *r, done_fn done, u16 cs, u16 ip, int iret)
{
    if (H->depth >= MAX_DEPTH) {
        kprintf("dpmi: real-mode nesting too deep\n");
        return 0;
    }
    struct ctx *c = &H->ctxs[H->depth++];
    c->pm = *r;
    c->done = done;
    u16 flags = (u16)cur_flags(r);
    go_v86(r, cs, ip, H->cl.privseg, (u16)(PRIV_PARAS * 16 - (H->depth - 1) * 0x100),
           H->cl.privseg, H->cl.privseg);
    if (iret)
        v86_push16(r, flags);
    v86_push16(r, ret_seg);
    v86_push16(r, ret_off);
    r->eflags &= ~(EFL_IF | EFL_TF);
    if (flags & EFL_IF)
        r->eflags |= iret ? 0 : EFL_IF;
    return 1;
}

int reflect_int(struct regs *r, u8 vec, done_fn done)
{
    if (vec == 0x10 && DOSHOST && i10_seg)
        return to_rm(r, done, i10_seg, i10_off, 1);
    return to_rm(r, done, peek16(vec * 4u + 2), peek16(vec * 4u), 1);
}

/* the same for an INT 21h the client makes itself: long file names
 * (AH=71h), which the kernel does at V86 code's INT 21h, are done here
 * as at INT 31h AX=0300h */
static int reflect21(struct regs *r, done_fn done)
{
    if (!reflect_int(r, 0x21, done))
        return 0;
    if ((r->eax & 0xFF00) == 0x7100)
        lfn_int21_entry(r);
    else
        winx_int21_entry(r);        /* a Windows program from a DOS VM */
    return 1;
}

/* Return stub hit in V86: restore the client and post-process. */
static void host_end(void);
static void rmcb_alloc(struct regs *r);
static void rmcb_free(struct regs *r);
/* Interrupts and callbacks from real mode go up to the client (0303h,
 * an IRQ in V86 mode to its protected-mode handler): a DOS VM's client,
 * and the DOS program the desktop handed the machine to (dosrun_out),
 * which runs in the system VM's host. DOS/4GW without 0303h passes
 * real-mode interrupts up by switching modes itself (LGDT in V86 mode:
 * Duke Nukem 3D's sound IRQ). The desktop's own client needs neither.
 */
#define UPCALLS (DOSHOST || handed_over())

static void rm_return(struct regs *r)
{
    if (handed_over() && !H->active && !H->depth)
        dosrun_back();              /* the program that had the machine has ended */
    if (!H->depth)
        panic("dpmi: return stub without a pending call");
    struct ctx *c = &H->ctxs[--H->depth];
    struct regs v = *r;
    *r = c->pm;
    if (c->done)
        c->done(r, &v, c);
}


static void done_int(struct regs *r, const struct regs *v, struct ctx *c)
{
    (void)c;
    r->eax = v->eax; r->ebx = v->ebx; r->ecx = v->ecx; r->edx = v->edx;
    r->esi = v->esi; r->edi = v->edi; r->ebp = v->ebp;
    r->eflags = (r->eflags & ~FLAG_MASK) | (v->eflags & FLAG_MASK);
    if (dpmi_trace)
        kprintf("dpmi:  -> ax=%x bx=%x cx=%x dx=%x si=%x di=%x es=%x cf=%u\n", v->eax, v->ebx, v->ecx, v->edx, v->esi, v->edi, v->v86_es, v->eflags & 1);
}

/* INT 21h AH=51h/62h of a 16-bit client: the PSP as a selector, as
 * Windows gives it (Borland's RTM keeps it in a segment register) */
static void done_psp(struct regs *r, const struct regs *v, struct ctx *c)
{
    done_int(r, v, c);
    u16 sel = seg_sel(LO16(v->ebx));
    if (sel)
        SET16(r->ebx, sel | 3);
}

static int psp_call(struct regs *r)
{
    u8 ah = (u8)(r->eax >> 8);
    if (!DOSHOST || H->cl.bits32)
        return 0;
    if (ah == 0x51 || ah == 0x62)
        return 1;
    if (ah == 0x50) {
        u64 *d = sel_desc((u16)r->ebx);
        if (d && desc_base(*d) < 0x100000 && !(desc_base(*d) & 15))
            SET16(r->ebx, desc_base(*d) >> 4);
    }
    return 0;
}

static void done_irq(struct regs *r, const struct regs *v, struct ctx *c)
{
    (void)r; (void)v; (void)c;
}

static void client_fault(struct regs *r);
static u32 fault_addr;              /* CR2 of the page fault being delivered */

/* n bytes at lin are the client's to read (or write): below the kernel,
 * not the VxDs' views of the VMs, and mapped for ring 3. Checked before
 * the host touches a client stack or structure on paths where a fault of
 * the host itself could not be turned into the client's (an interrupt
 * delivered at a VM switch, the return from a real-mode call). */
int client_mem(uptr lin, u32 n, int write)
{
    if (lin + n < lin || lin + n > KBASE - 0x100 ||
        (lin + n > CLIENT_LIN_END && lin < SHARED_LIN_BASE))
        return 0;
    for (uptr p = lin & ~0xFFFu; p < lin + n; p += 0x1000)
        if (!mm_user_access(p, write))
            return 0;
    return 1;
}

/* A 16-bit VxD API can return data below the caller's SP. If the buffer
 * includes part of the far call frame, finish the return before copying
 * (see the Windows 98 VDD test in docs/cleanroom/vdd.md). Otherwise the
 * PM stub's ordinary RETF does the return. */
void *dpmi_pm_output(struct regs *r, u32 bytes)
{
    u64 *data = sel_desc((u16)r->es);
    u32 off = LO16(r->edi);
    if (!data || ((*data >> 40) & 0xFE) != 0xF2 || !bytes ||
        bytes > 0x10000 - off || off + bytes - 1 > desc_limit(*data))
        return NULL;
    uptr p = desc_base(*data) + off;
    if (!client_mem(p, bytes, 1))
        return NULL;
    int big = sel_big((u16)r->ss);
    u32 sp = big ? r->esp : LO16(r->esp);
    uptr frame = sel_base((u16)r->ss) + sp;
    if (p < frame + 4 && frame < p + bytes) {
        if ((!big && sp > 0xFFFC) || !client_mem(frame, 4, 0))
            return NULL;
        u16 ip = peek16(frame), cs = peek16(frame + 2);
        u64 *code = sel_desc(cs);
        if ((cs & 3) != 3 || !code || ((*code >> 40) & 0xFC) != 0xF8 || ip > desc_limit(*code))
            return NULL;
        r->cs = cs;
        r->eip = ip;
        r->esp = big ? sp + 4 : (r->esp & 0xFFFF0000u) | LO16(sp + 4);
    }
    return (void *)p;
}

/* The client's stack or structure at lin cannot be used: its page fault */
static void client_bad_mem(struct regs *r, uptr lin, int write)
{
    kprintf("dpmi: bad client memory at %p (to be %s by the host, for the client at %x:%p)\n",
            lin, write ? "written" : "read", r->cs, r->eip);
    r->vec = 14;
    r->err = write ? 6 : 4;
    fault_addr = lin;
    client_fault(r);
}

/* Pushes an interrupt frame on the client stack and enters sel:off.
 * 0: the stack cannot take it, and the client got a page fault instead. */
static int pm_push_frame(struct regs *r, u32 sel, u32 off, int bits32)
{
    uptr base = sel_base((u16)r->ss);
    int big = sel_big((u16)r->ss);
    u32 sp = big ? r->esp : LO16(r->esp);
    u32 n = bits32 ? 12 : 6, low = big ? sp - n : LO16(sp - n);
    if ((!big && low > 0x10000 - n) || !client_mem(base + low, n, 1)) {
        client_bad_mem(r, base + low, 1);
        return 0;
    }
    u32 fl = cur_flags(r);
    if (bits32) {
        sp -= 12;
        poke32(base + sp, r->eip);
        poke32(base + sp + 4, r->cs);
        poke32(base + sp + 8, fl);
    } else {
        sp -= 6;
        poke16(base + LO16(sp), (u16)r->eip);
        poke16(base + LO16(sp + 2), (u16)r->cs);
        poke16(base + LO16(sp + 4), (u16)fl);
    }
    r->esp = big ? sp : (r->esp & 0xFFFF0000u) | LO16(sp);
    /* a DOS VM's client: a software interrupt leaves vif as it is (the
     * handler's IRET could not set it again) */
    r->eflags &= DOSHOST ? ~EFL_TF : ~(EFL_IF | EFL_TF);
    r->cs = sel;
    r->eip = off;
    return 1;
}

static int pm_push_int(struct regs *r, u32 sel, u32 off)
{
    return pm_push_frame(r, sel, off, H->cl.bits32);
}

/* An INT 2Fh hook in a Win16 driver executes IRET even though its
 * enclosing DPMI client (W16HOST) is 32-bit. The host's INT 21h
 * thunk has its own IRETD convention. */
static int win16_mux(const struct regs *r, u32 vec)
{
    return vec == 0x2F && !DOSHOST && H->as_tab[H->cur_as].i21_sel &&
           !sel_big((u16)r->ss) && !sel_big((u16)H->pmvec_sel[vec]);
}

/* IRET from the client stack (used after a default host vector stub).
 * hw: the vector is a hardware interrupt's, so the interrupted code gets
 * its own flags back from the frame; else the arithmetic flags are the
 * handler's result (CF of INT 21h and so on). */
static void pm_pop_frame(struct regs *r, int hw, int bits32)
{
    uptr base = sel_base((u16)r->ss);
    int big = sel_big((u16)r->ss);
    u32 sp = big ? r->esp : LO16(r->esp);
    u32 keep = r->eflags & FLAG_MASK;
    u32 n = bits32 ? 12 : 6;
    if ((!big && sp > 0x10000 - n) || !client_mem(base + sp, n, 0)) {
        client_bad_mem(r, base + sp, 0);
        return;
    }
    if (bits32) {
        r->eip = peek32(base + sp);
        r->cs = peek32(base + sp + 4) & 0xFFFF;
        r->eflags = peek32(base + sp + 8);
        sp += 12;
    } else {
        r->eip = peek16(base + LO16(sp));
        r->cs = peek16(base + LO16(sp + 2));
        r->eflags = (r->eflags & 0xFFFF0000u) | peek16(base + LO16(sp + 4));
        sp += 6;
    }
    if (DOSHOST)
        vif_set(r->eflags & EFL_IF);
    if (hw)
        keep = r->eflags & FLAG_MASK;
    r->eflags = pm_fl((r->eflags & ~FLAG_MASK) | keep | 2) & ~(EFL_VM | 0x4000u);
    r->esp = big ? sp : (r->esp & 0xFFFF0000u) | LO16(sp);
}

void pm_pop_iret(struct regs *r, int hw)
{
    pm_pop_frame(r, hw, H->cl.bits32);
}

/* Is vec where the client sees one of the 16 hardware interrupts? */
static int irq_vector(u32 vec)
{
    for (u32 i = 0; i < 16; i++)
        if (vpic_vector(i) == vec)
            return 1;
    return 0;
}

/* The client chained to the host's default handler of a vector (r: at
 * the stub, whose offset is the vector times 4). For a software interrupt
 * the real-mode handler's registers and arithmetic flags are its result.
 * A hardware interrupt has no result: the code it interrupted gets its
 * registers and flags back as they were, whatever the real-mode handler
 * (the BIOS's 32-bit code among them) left in them. Else a failed 0501h
 * (CF set) looked as if it had worked, and System Shock, whose timer
 * handler chains down, divided by a register the BIOS had cleared. */
static void done_stub(struct regs *r, const struct regs *v, struct ctx *c)
{
    u32 vec = r->eip / 4;
    int hw = irq_vector(vec);
    if (!hw)
        done_int(r, v, c);
    /* A Win16 hook may jump to the old vector with its frame intact. */
    pm_pop_frame(r, hw, H->cl.bits32 && !win16_mux(r, vec));
}

/* the same through the default handler the client chained to */
static void done_psp(struct regs *r, const struct regs *v, struct ctx *c);
static void done_stub_psp(struct regs *r, const struct regs *v, struct ctx *c)
{
    done_psp(r, v, c);
    pm_pop_iret(r, 0);
}

/* INT 21h AH=50h/51h/62h of a 16-bit DOS client: the PSP is a selector
 * in protected mode, as in Windows (Borland's RTM sets the PSP of the
 * program it loads and keeps it in a segment register). 50h: BX becomes
 * the segment; 1 for 51h/62h, whose result becomes a selector. */
static int psp_call(struct regs *r);

static int is_default(u32 vec)
{
    return H->pmvec_sel[vec] == SEL_HOSTCODE && H->pmvec_off[vec] == vec * 4;
}

/* ------------------------------------------------------------ cleanup */

static void as_switch(u32 a);
static void as_drop(u32 a);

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

static void cleanup(void)
{
    if (H->active)
        vmm_pm_app(0, H->cl.bits32);   /* End_PM_App */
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
    H->exc_eip = H->exc_spare = 0;
    H->exc_spare_ct = -1;
    for (u32 a = 1; a < H->as_cap; a++)
        if (H->as_tab[a].used)
            as_drop(a);
    for (int i = 0; i < H->blocks_top; i++) {
        if (!H->blocks[i].used)
            continue;
        mm_unmap_n(H->blocks[i].lin, H->blocks[i].npages, !H->blocks[i].phys_map);
        H->blocks[i].used = 0;
    }
    for (u32 v = 0; v < 256; v++) {
        if (H->rmvec_saved[v] && (!DOSHOST || rm_client_code(peek16(v * 4 + 2), peek16(v * 4)))) {
            poke16(v * 4, H->rmvec_orig[v][1]);
            poke16(v * 4 + 2, H->rmvec_orig[v][0]);
            H->rmvec_saved[v] = 0;
        }
    }
    if (H->cl.psp)
        poke16(((uptr)H->cl.psp << 4) + 0x2C, H->cl.env_seg);
    /* The system host survives a client exit. A resident VxD may
     * return its own selectors to the next client of the same VM. */
    for (u32 i = 0; i < LDT_ENTRIES; i++) {
        if (H->ldt_used[i] == LDT_VXD)
            continue;
        H->ldt_used[i] = 0;
        H->ldt[i] = 0;
    }
    H->nest_sel = 0;
    H->nseg_cache = 0;
    H->depth = 0;
    LIN_NEXT = CLIENT_LIN_BASE;
    H->shared_next = SHARED_DYN_BASE;
    if (!DOSHOST)
        video_ldt = 0;
    H->nup = 0;
    H->nirqf = 0;
    H->up_sel = H->rmcb_ss = 0;
    H->exc_sel = H->ldt_ro_sel = H->dta_sel = 0;
    H->mouse_cb = 0;
    memset(H->rmcb, 0, sizeof H->rmcb);
    H->vif = 1;
    H->active = 0;
}

/* Ends the client: back to its real-mode context and DOS function 4Ch. */
void client_terminate(struct regs *r, u8 code)
{
    kprintf("dpmi: client exits with code %u\n", code);
    cleanup();
    go_v86(r, H->cl.rm_cs, H->cl.rm_ip, H->cl.rm_ss, H->cl.rm_sp, H->cl.psp, H->cl.psp);
    r->eax = 0x4C00u | code;
    r->eflags |= EFL_IF;
    v86_reflect(r, 0x21);
    host_end();
}

/* ------------------------------------------------------ memory blocks */


/* Table t of the running host (n entries of esize bytes, *cap of them
 * now) holds at least n: it doubles, the new entries zeroed. 0 if that
 * is past max or there is no memory (the table stays as it was). The
 * tables move when they grow: hold an index, not a pointer, across a
 * call that may add an entry. */
static int host_grow(void **t, u32 *cap, u32 esize, u32 n, u32 max)
{
    if (n <= *cap)
        return 1;
    if (n > max)
        return 0;
    u32 c = *cap ? *cap : 8;
    while (c < n)
        c *= 2;
    if (c > max)
        c = max;
    if (*t)
        vm_fpu_detach();            /* the threads' FPU images may move */
    void *q = *t ? heap_realloc(*t, c * esize, 1) : heap_alloc(c * esize, 1);
    if (!q)
        return 0;
    *t = q;
    *cap = c;
    return 1;
}
#define GROW(tab, cap, n, max) host_grow((void **)&(tab), &(cap), sizeof *(tab), (n), (max))

static int block_new(void)
{
    int i = 0;
    while (i < H->blocks_top && H->blocks[i].used)
        i++;
    if (!GROW(H->blocks, H->blocks_cap, (u32)i + 1, MAX_BLOCKS))
        return -1;
    if (i >= H->blocks_top)
        H->blocks_top = i + 1;
    return i;
}

/* The used block that overlaps [lin, lin + npages pages), or -1. Private
 * blocks of other address spaces do not count. */
static int block_at(u32 lin, u32 npages)
{
    for (int b = 0; b < H->blocks_top; b++)
        if (H->blocks[b].used && (H->blocks[b].as == AS_SHARED || H->blocks[b].as == H->cur_as) &&
            lin < H->blocks[b].lin + (H->blocks[b].npages + 1) * 4096 &&
            H->blocks[b].lin < (u64)lin + (u64)npages * 4096)
            return b;
    return -1;
}

/* Blocks at a fixed address (INT 31h/0504h): the client range, or the
 * 9x shared arena below the kernel (where KERNEL32 lives in Windows 98). */

/* The next free range of npages pages and an unmapped guard page in
 * [base, end): upwards from *next, and once more from the base when the
 * end is reached, so that freed ranges are used again. */
static u32 range_take(u32 *next, u32 base, u32 end, u32 npages)
{
    for (int pass = 0; pass < 2; pass++) {
        int o;
        while (*next < end && (o = block_at(*next, npages + 1)) >= 0)
            *next = H->blocks[o].lin + (H->blocks[o].npages + 1) * 4096;
        if (fits(*next, npages, end)) {
            u32 lin = *next;
            *next += (npages + 1) * 4096;
            return lin;
        }
        *next = base;
    }
    return 0;
}

static u32 shared_take(u32 npages)
{
    return range_take(&H->shared_next, SHARED_DYN_BASE, SHARED_DYN_END, npages);
}

int dpmi_video_client(void) { return !DOSHOST && !handed_over(); }

/* A pinned physical mapping owned by the display services. VFlatD
 * installs the PTEs on first access. */
u32 dpmi_video_reserve(u32 pages)
{
    if (!dpmi_video_client() || !pages || pages > 256)
        return 0;
    int b = block_new();
    u32 lin = b < 0 ? 0 : shared_take(pages);
    if (lin)
        H->blocks[b] = (struct blk){ .lin = lin, .size = pages << 12, .npages = pages,
                                    .used = 1, .phys_map = 1, .as = AS_SHARED, .pinned = 1 };
    return lin;
}

/* A mini-VDD can return the LDT to its display driver through the
 * client registers. Give the desktop a read-only view of the live
 * descriptors. The block goes away with the DPMI client. */
u32 dpmi_video_ldt(u32 base, u32 limit)
{
    if (base != (u32)host0.ldt || limit != sizeof host0.ldt - 1 || !dpmi_video_client())
        return base;
    if (!video_ldt) {
        u32 lin = dpmi_video_reserve(sizeof host0.ldt / 4096);
        if (!lin)
            return 0;
        for (u32 off = 0; off < sizeof host0.ldt; off += 4096) {
            u32 phys = mm_lin2phys(base + off);
            if (phys == 0xFFFFFFFFu || !mm_map_user(lin + off, phys, 0)) {
                dpmi_unmap_shared(lin);
                return 0;
            }
        }
        video_ldt = lin;
    }
    return video_ldt;
}

/* Next free client range of npages pages, with an unmapped guard page.
 * A DOS VM's client gets the lowest range that fits (first fit), so a
 * block freed and allocated again with the same size comes back at the
 * same address, as from Windows 98's DPMI host: Fallout's DOS version
 * frees its music stream buffers (0502h) and makes new ones while the
 * HMI sound driver may still hold a pointer into the old ones. */
static u32 lin_take(u32 npages)
{
    if (DOSHOST) {
        u32 at = CLIENT_LIN_BASE;
        return range_take(&at, CLIENT_LIN_BASE, CLIENT_LIN_END, npages);
    }
    return range_take(&LIN_NEXT, CLIENT_LIN_BASE, CLIENT_LIN_END, npages);
}

/* Frames a new block leaves for the kernel's own needs (page tables,
 * its heap, new address spaces). */
#define KERNEL_SPARE 64u

/* want: a fixed address, 0 for any private one, 1 for any shared one.
 * committed: every page has a frame promised, so the block must fit in
 * free memory; else it is address space whose pages get frames when they
 * are committed (vendor API 305h) or, while memory lasts, touched. */
static int mem_alloc_at(u32 size, u32 want, int committed, u32 *lin)
{
    u32 npages = (size + 4095) / 4096;
    int b = block_new();
    if (b < 0 || !npages || size > CLIENT_LIN_END - CLIENT_LIN_BASE)
        return 0;
    if (H->dos_quota && npages > H->dos_quota - H->dos_pages)
        return 0;                   /* the VM's DPMI memory is used up */
    /* past the free memory: the swap file backs the promise (made now
     * if it is the first time, grown if it is short) */
    if (committed && npages + KERNEL_SPARE > mm_commit_frames() && !swap_prepare_for(npages + KERNEL_SPARE))
        return 0;
    if (DOSHOST && want == 1)
        want = 0;                   /* a DOS VM's client has no shared arena */
    if (want > 1) {
        if ((want & 0xFFF) ||
            !((want >= CLIENT_LIN_BASE && fits(want, npages, CLIENT_LIN_END)) ||
              (!DOSHOST && want >= SHARED_LIN_BASE && fits(want, npages, SHARED_LIN_END))) ||
            block_at(want, npages) >= 0)
            return 0;
    } else if (!(want = want ? shared_take(npages) : lin_take(npages)))
        return 0;
    u32 p = mm_map_demand_n(want, npages, 1, committed);
    if (p < npages) {               /* no memory for the page tables */
        mm_unmap_n(want, p, 0);
        return 0;
    }
    H->blocks[b].lin = want;
    H->blocks[b].size = size;
    H->blocks[b].npages = npages;
    H->blocks[b].used = 1;
    H->blocks[b].phys_map = 0;
    H->blocks[b].pinned = 0;
    H->blocks[b].as = want >= CLIENT_LIN_END ? AS_SHARED : (u8)H->cur_as;
    H->dos_pages += H->dos_quota ? npages : 0;
    *lin = want;
    return b + 1;
}

/* For kdrv.c (vendor API 40Ch-40Eh): a block of the shared area on
 * physical pages, writable, with the caching bits cache (PWT/PCD); own:
 * the frames belong to the block and are freed with it. Returns the
 * linear address of phys, 0 if there is no room. */
static u32 map_shared(u32 phys, u32 size, u32 cache, int own);

/* the system client's (kdrv.c runs for it), whichever VM runs */
u32 dpmi_map_shared(u32 phys, u32 size, u32 cache, int own)
{
    struct dpmi_host *keep = H;
    H = &host0;
    u32 lin = map_shared(phys, size, cache, own);
    H = keep;
    return lin;
}

static u32 map_shared(u32 phys, u32 size, u32 cache, int own)
{
    u32 off = phys & 0xFFF, npages = (off + size + 4095) / 4096;
    int b = block_new();
    u32 lin = b < 0 || !size ? 0 : shared_take(npages);
    if (!lin)
        return 0;
    u32 p = 0;
    while (p < npages && mm_map_user_cache(lin + p * 4096, (phys & ~0xFFFu) + p * 4096, cache))
        p++;
    if (p < npages) {
        while (p)
            mm_unmap(lin + --p * 4096);
        return 0;
    }
    H->blocks[b].lin = lin; H->blocks[b].size = size; H->blocks[b].npages = npages;
    H->blocks[b].used = 1; H->blocks[b].phys_map = !own; H->blocks[b].pinned = (u8)own; H->blocks[b].as = AS_SHARED;
    return lin + off;
}

static void mem_free(int b);

/* a block dpmi_map_shared made: unmapped (and its frames freed if it owns them) */
int dpmi_unmap_shared(u32 lin)
{
    struct dpmi_host *keep = H;
    int ok = 0;
    H = &host0;
    for (int b = 0; b < H->blocks_top && !ok; b++)
        if (H->blocks[b].used && H->blocks[b].as == AS_SHARED && H->blocks[b].lin == (lin & ~0xFFFu)) {
            mem_free(b);
            ok = 1;
        }
    H = keep;
    return ok;
}

/* [lin, lin + npages pages) lies in one block of memory the caller owns */
static int block_holds(u32 lin, u32 npages)
{
    for (int b = 0; b < H->blocks_top; b++)
        if (H->blocks[b].used && !H->blocks[b].phys_map &&
            (H->blocks[b].as == AS_SHARED || H->blocks[b].as == H->cur_as) &&
            lin >= H->blocks[b].lin && npages <= H->blocks[b].npages &&
            (lin - H->blocks[b].lin) / 4096 <= H->blocks[b].npages - npages)
            return 1;
    return 0;
}

static int mem_alloc(u32 size, u32 *lin) { return mem_alloc_at(size, 0, 1, lin); }

static void mem_free(int b)
{
    mm_unmap_n(H->blocks[b].lin, H->blocks[b].npages, !H->blocks[b].phys_map);
    H->blocks[b].used = 0;
    if (H->dos_quota && !H->blocks[b].phys_map)
        H->dos_pages -= H->blocks[b].npages;
    /* the block taken last gives its range back at once (a reservation
     * that could not be committed, a temporary buffer): the same page
     * tables serve the next one */
    u32 end = H->blocks[b].lin + (H->blocks[b].npages + 1) * 4096;
    if (H->blocks[b].as == AS_SHARED) {
        if (dpmi_video_client())
            dpmi_video_forget(H->blocks[b].lin, H->blocks[b].npages);
        if (!DOSHOST && H->blocks[b].lin == video_ldt)
            video_ldt = 0;
        if (H->shared_next == end && H->blocks[b].lin >= SHARED_DYN_BASE)
            H->shared_next = H->blocks[b].lin;
    } else if (H->blocks[b].as == H->cur_as && LIN_NEXT == end) {
        LIN_NEXT = H->blocks[b].lin;
    }
}

static int handle_ok(u32 h)
{
    return h >= 1 && h <= (u32)H->blocks_top && H->blocks[h - 1].used &&
           !(H->blocks[h - 1].phys_map && H->blocks[h - 1].pinned) &&
           (H->blocks[h - 1].as == AS_SHARED || H->blocks[h - 1].as == H->cur_as);
}

/* -------------------------------------------------------- address spaces */

static void as_switch(u32 a)
{
    if (a == H->cur_as)
        return;
    mm_swap_pdes(H->as_tab[H->cur_as].pdes, H->as_tab[a].pdes, AS_PDE_FIRST, AS_PDE_N);
    H->cur_as = a;
}

/* 0: none free, or no memory */
static u32 as_new(void)
{
    u32 f;
    if (!H->as_tab[0].pdes) {
        if (!(f = frame_alloc()))
            return 0;
        H->as_tab[0].pdes = P2V(f);
    }
    u32 a = 1;
    while (a < H->as_cap && H->as_tab[a].used)
        a++;
    if (!GROW(H->as_tab, H->as_cap, a + 1, MAX_AS) || !(f = frame_alloc()))
        return 0;
    H->as_tab[a].used = 1;
    H->as_tab[a].lin_next = CLIENT_LIN_BASE;
    H->as_tab[a].i21_sel = 0;
    H->as_tab[a].pdes = P2V(f);         /* zeroed: nothing mapped */
    return a;
}

/* 1 if ring 3 may read (write) the n bytes at lin of the running address
 * space: program memory below the kernel, pages there or brought in */
static int as_user_ok(u32 lin, u32 n, int write)
{
    if (lin < CLIENT_LIN_BASE || lin + n < lin || lin + n > 0xC0000000u)
        return 0;
    for (u32 p = lin & ~0xFFFu; p < lin + n; p += 0x1000)
        if (!mm_user_access(p, write))
            return 0;
    return 1;
}

/* For 324h: n bytes from src to dst, one of them in address space a and
 * the other in the running one (to_other: dst is a's). Copied page by
 * page through a buffer of the kernel's, each side checked in its own
 * address space; returns the bytes copied, up to the first page that is
 * not there. */
static u32 as_copy(u32 a, u32 src, u32 dst, u32 n, int to_other)
{
    static u8 buf[4096];
    u32 done = 0, mine = H->cur_as;
    while (done < n) {
        u32 s = src + done, d = dst + done, c = n - done;
        if (c > 4096 - (s & 0xFFF))
            c = 4096 - (s & 0xFFF);
        if (c > 4096 - (d & 0xFFF))
            c = 4096 - (d & 0xFFF);
        as_switch(to_other ? mine : a);
        int ok = as_user_ok(s, c, 0);
        if (ok)
            memcpy(buf, (const void *)s, c);
        as_switch(to_other ? a : mine);
        ok = ok && as_user_ok(d, c, 1);
        if (ok)
            memcpy((void *)d, buf, c);
        as_switch(mine);
        if (!ok)
            break;
        done += c;
    }
    return done;
}

/* Frees address space a (not the current one) with its memory. */
static void as_drop(u32 a)
{
    gart_as_gone((int)a);           /* its AGP memory (DirectDraw's nonlocal heaps) */
    u32 keep = H->cur_as;
    as_switch(a);
    for (int i = 0; i < H->blocks_top; i++) {
        if (!H->blocks[i].used || H->blocks[i].as != a)
            continue;
        mm_unmap_n(H->blocks[i].lin, H->blocks[i].npages, !H->blocks[i].phys_map);
        H->blocks[i].used = 0;
    }
    as_switch(keep);
    mm_free_pdes(H->as_tab[a].pdes, AS_PDE_N);
    frame_free(V2P(H->as_tab[a].pdes));
    H->as_tab[a].pdes = 0;
    H->as_tab[a].used = 0;
}

u32 mm_period;                       /* PIT counts the Win32 programs' timers want (31Fh), 0: none */

/* ------------------------------------------------------------ threads */

/* Threads of the client (made by KERNEL32 through the vendor API): each
 * is a saved ring-3 protected-mode context with its own FPU state, in one
 * of the address spaces. Thread 0 is the client as it entered protected
 * mode. KERNEL32 switches between them when one waits (312h, round robin
 * over all of them); the timer switches to the next one while a thread
 * runs the program's own code (from CLIENT_LIN_BASE to the shared arena),
 * so the system DLLs above it are never interrupted and need no locks
 * (our choice). When a quantum ends, the ready thread of the highest
 * priority (31Dh, 1-31 as Win32 counts them, 8 normal) runs next, round
 * robin among equals; one that has waited CT_STARVED ms runs before them
 * all, once. A thread that starts to wait (318h) hands the CPU on by
 * priority too (ct_next_wait). Yields (312h) go round robin, whatever
 * the priority: a thread that polls (a critical section held by another)
 * must let the others run (our choice). The timer also lets a thread of
 * a higher priority in at once when its wait ends (dpmi_preempt). */
#define CT_QUANTUM 20               /* ms */
#define CT_STARVED 2000             /* ms */
/* CT_IOWAIT: given up in a call that waits for the disk (kio.c), its
 * registers back at the call; it runs (and makes the call again) when a
 * background request of the disk ends. */
enum { CT_FREE, CT_RUN, CT_SUSPENDED, CT_WAIT, CT_IOWAIT };

void ct_reset(void)
{
    vm_fpu_detach();
    memset(H->cts, 0, H->ct_cap * sizeof *H->cts);
    H->cts[0].state = CT_RUN;
    H->cts[0].prio = CT_PRIO_NORMAL;
    H->ct_cur = 0;
    H->ct_top = 1;
    sched_hint.alone = 0;
}

/* r (the frame we return to) becomes thread n's context. The quantum
 * goes on: for a thread that hands the CPU to the one it waits for (31Ah,
 * 31Bh), which works on its behalf. */
static struct ct *ct_handoff(struct regs *r, u32 n)
{
    struct ct *o = &H->cts[H->ct_cur], *t = &H->cts[n];
    /* These switches are between protected-mode clients. The four
     * V86 segment registers are not part of their interrupt frame. */
    enum { bytes = __builtin_offsetof(struct regs, v86_es) };
    _Static_assert(bytes % 4 == 0, "protected-mode frame in dwords");
    copy_dwords(&o->regs, r, bytes / 4);
    vm_fpu_switch(o->fpu, &o->fpu_valid, t->fpu, t->fpu_valid);
    as_switch(t->as);
    copy_dwords(r, &t->regs, bytes / 4);
    H->ct_cur = n;
    return t;
}

/* the same, and thread n gets a quantum of its own */
static void ct_switch(struct regs *r, u32 n)
{
    struct ct *t = ct_handoff(r, n);
    H->ct_since = t->ran_ms = vtd_ms_seen();
}

/* A thread waiting for messages (318h) does not run until it is woken
 * (319h), its time comes or, if it asked for it, a hardware interrupt
 * other than the timer arrives (input, a sound card). So an idle GUI
 * program costs nothing while another one works, instead of a trip
 * through its message loop at every yield. */
#define NO_DUE 0xFFFFFFFFu
/* Only scans without a clock sample need the slack check. Keep this
 * path out of the per-thread test in the timer and wait loops. */
static __attribute__((noinline)) int ct_due(u32 due, u32 *now)
{
    if ((int)(due - vtd_ms_seen()) > (int)vtd_ms_slack())
        return 0;
    *now = vtd_ms();
    return (int)(*now - due) >= 0;
}

static inline __attribute__((always_inline)) int ct_ready(struct ct *t, u32 *now)
{
    if (t->state == CT_RUN)
        return 1;
    if (t->state == CT_IOWAIT && t->io_gen != kio_gen) {
        t->state = CT_RUN;          /* its call is made again */
        return 1;
    }
    if (t->state != CT_WAIT)
        return 0;
    if (t->wake_input && t->wake_irqs != irq_events)
        goto wake;
    if (t->wake_cad && t->cad_seen != sched_hint.cad)
        goto wake;
    if (t->wake_power && t->power_seen != sched_hint.power)
        goto wake;
    if (t->wake_ms == NO_DUE)
        return 0;
    if (*now == NO_DUE) {
        if (!ct_due(t->wake_ms, now))
            return 0;
    } else if ((int)(*now - t->wake_ms) < 0)
        return 0;
wake:
    t->state = CT_RUN;
    t->woke = 2;
    t->regs.eax = 2;                /* what its 318h returns when it runs again */
    return 1;
}

/* the next thread that may run after the current one (same address space
 * only if same_as); -1 if none. *wrapped: the search passed thread 0.
 * any: a waiting thread too when none can run (one has to be current). */
static int ct_next_any(int same_as, int *wrapped, int any)
{
    u32 now = NO_DUE;
    int waiting = -1;
    while (H->ct_top > 1 && H->cts[H->ct_top - 1].state == CT_FREE && H->ct_top - 1 != H->ct_cur)
        H->ct_top--;
    for (u32 k = 1; k < H->ct_top; k++) {
        u32 j = H->ct_cur + k < H->ct_top ? H->ct_cur + k : H->ct_cur + k - H->ct_top;
        if (H->cts[j].state == CT_FREE || (same_as && H->cts[j].as != H->cts[H->ct_cur].as))
            continue;
        if (!ct_ready(&H->cts[j], &now)) {
            if ((H->cts[j].state == CT_WAIT || H->cts[j].state == CT_IOWAIT) && waiting < 0)
                waiting = (int)j;
            continue;
        }
        if (wrapped)
            *wrapped = j <= H->ct_cur;
        return (int)j;
    }
    if (any && waiting >= 0) {
        if (wrapped)
            *wrapped = 1;
        if (H->cts[waiting].state == CT_IOWAIT)
            H->cts[waiting].state = CT_RUN;     /* it makes its call again and waits there */
        return waiting;
    }
    return -1;
}

static int ct_next(int same_as, int *wrapped) { return ct_next_any(same_as, wrapped, 0); }

/* When a quantum ends: the ready thread that runs next by priority (see
 * above), or -1 when the current one goes on (nothing ready of its
 * priority or higher). With all threads at one priority, as ct_next. */
static int ct_next_prio(u32 now)
{
    int best = -1, best_p = H->cts[H->ct_cur].prio;
    for (u32 k = 1; k < H->ct_top; k++) {
        u32 j = H->ct_cur + k < H->ct_top ? H->ct_cur + k : H->ct_cur + k - H->ct_top;
        if (H->cts[j].state == CT_FREE || !ct_ready(&H->cts[j], &now))
            continue;
        int p = (int)(now - H->cts[j].ran_ms) >= CT_STARVED ? 32 : H->cts[j].prio;
        if (p > best_p || (p == best_p && best < 0)) {
            best = (int)j;
            best_p = p;
        }
    }
    return best;
}

/* When the current thread starts to wait (318h): the ready thread of the
 * highest priority, and of those the one that got the CPU longest ago
 * (one starved for CT_STARVED ms counts as the highest); -1 if none. As
 * Windows does when a thread blocks: with plain round robin here, a
 * time-critical thread that waits for its next tick handed the CPU back
 * to the busy thread it had just interrupted, and a waiting thread of the
 * same priority as that one never got its turn (Need for Speed II's
 * timer thread, behind its spinning main thread). */
static int ct_next_wait(u32 now)
{
    u32 seen = now == NO_DUE ? vtd_ms_seen() : now;
    struct ct *base = H->cts, *end = base + H->ct_top, *cur = base + H->ct_cur;
    struct ct *best = NULL;
    int best_p = -1;
    u32 best_age = 0;
    /* Walk the array in round-robin order. Only the winner needs an index. */
    for (struct ct *t = cur + 1; ; t++) {
        if (t == end)
            t = base;
        if (t == cur)
            break;
        if (!ct_ready(t, &now))
            continue;
        u32 age = seen - t->ran_ms;
        int p = (int)age >= CT_STARVED ? 32 : t->prio;
        if (p > best_p || (p == best_p && age > best_age)) {
            best = t;
            best_p = p;
            best_age = age;
        }
    }
    return best ? (int)(best - base) : -1;
}

static void ct_wake(struct dpmi_host *h, u32 i)
{
    struct ct *t = &h->cts[i];
    if (t->state == CT_WAIT) {
        t->state = CT_RUN;
        t->woke = 0;
        if (i != h->ct_cur)
            t->regs.eax = 0;
    }
}

static void ct_wake_all(struct dpmi_host *h)
{
    for (u32 i = 0; i < h->ct_top; i++)
        ct_wake(h, i);
}

/* Every waiting thread of the Win32 programs (host0) runs again, as 319h
 * with -1: for an event set from ring 0 (VWIN32), which KERNEL32's
 * blocked waits do not hear of otherwise. */
void dpmi_wake_all(void)
{
    if (host0.active)
        ct_wake_all(&host0);
}

/* kio.c: the running thread waits for the disk (a background read, gen
 * as kio_gen was): if another thread can run, it does, and this one's
 * registers go back to its call (rewind bytes, EAX as made). 0 if none
 * can (the caller then waits as before, or gives the whole VM up). */
int dpmi_io_block(struct regs *r, u32 gen, u32 rewind, u32 eax)
{
    if (DOSHOST || !H->active || vm_cur != dpmi_vm || H->depth)
        return 0;
    struct ct *t = &H->cts[H->ct_cur];
    int n = ct_next_wait(NO_DUE);
    if (n < 0)
        return 0;
    t->state = CT_IOWAIT;
    t->io_gen = gen;
    r->eip -= rewind;
    r->eax = eax;
    ct_switch(r, (u32)n);
    return 1;
}

/* kio.c, at the drive's interrupt: a thread whose wait for the disk
 * ended, of the running one's priority or higher, gets the CPU now, if
 * the running thread may be preempted here (as on the timer) */
int dpmi_io_wake(struct regs *r)
{
    if (DOSHOST || !H->active || vm_cur != dpmi_vm || H->depth || (r->eflags & EFL_VM) || (r->cs & 3) != 3 ||
        !(r->eflags & EFL_IF) || r->eip < CLIENT_LIN_BASE || r->eip >= SHARED_LIN_BASE)
        return 0;
    int best = -1;
    u32 bp = H->cts[H->ct_cur].prio;
    for (u32 j = 0; j < H->ct_top; j++)
        if (j != H->ct_cur && H->cts[j].state == CT_IOWAIT && H->cts[j].io_gen != kio_gen &&
            H->cts[j].prio >= bp) {
            best = (int)j;
            bp = H->cts[j].prio;
        }
    if (best < 0)
        return 0;
    H->cts[best].state = CT_RUN;
    ct_switch(r, (u32)best);
    return 1;
}

/* vm.c: a thread of the Win32 programs other than the current one can
 * run (VM 1 given up for the disk runs again then) */
int dpmi_host0_ready(void)
{
    struct dpmi_host *h = &host0;
    u32 now = NO_DUE;
    if (!h->active)
        return 0;
    for (u32 i = 0; i < h->ct_top; i++)
        if (i != h->ct_cur && h->cts[i].state != CT_FREE && ct_ready(&h->cts[i], &now))
            return 1;
    return 0;
}

/* cpu.c: a page fault of the running thread in the program's own code,
 * where the timer could switch threads anyway: it may wait for the disk
 * as another thread runs (kio.c) */
int dpmi_fault_may_wait(const struct regs *r)
{
    return !DOSHOST && H->active && vm_cur == dpmi_vm && !H->depth && !(r->eflags & EFL_VM) &&
           (r->cs & 3) == 3 && (r->eflags & EFL_IF) && r->eip >= CLIENT_LIN_BASE && r->eip < SHARED_LIN_BASE;
}

/* The earliest time a waiting thread wakes, NO_DUE if none has one. */
static u32 ct_first_due(void)
{
    u32 due = NO_DUE, now = vtd_ms_seen();
    for (u32 i = 0; i < H->ct_top; i++)
        if (H->cts[i].state == CT_WAIT && H->cts[i].wake_ms != NO_DUE &&
            (due == NO_DUE || (int)(H->cts[i].wake_ms - now) < (int)(due - now)))
            due = H->cts[i].wake_ms;
    return due;
}

/* The watchdog. The timer never preempts a thread inside the system
 * DLLs, so one that loops there (a bug of ours) holds up every program.
 * When the timer finds the same thread in the shared area on every tick
 * for WD_MS, with no vendor call (a wait, a yield, a message handed over)
 * in between, the kernel says so in its log once and leaves the thread's
 * id + 1 in the hint page (stuck). Ctrl+Alt+Del pressed meanwhile ends
 * that thread's process: the thread gets an exception that KERNEL32 does
 * not offer to the program's handlers (EXC_KILL, exc.c), as Windows 98's
 * Close Program ends a program that does not answer. Without the
 * watchdog only a restart would help; the system DLLs' state may be left
 * half changed, so this is the last resort, not a cure. */
#define WD_MS 5000
#define EXC_KILL 0x200u             /* in vec: end the process, ask no handler */
static u32 wd_ct = 0xFFFFFFFFu, wd_calls, wd_since, wd_cad, wd_told;
static int exc_push(struct regs *r, u32 vec);

static void watchdog(struct regs *r)
{
    if ((r->eflags & EFL_VM) || (r->cs & 3) != 3 || r->eip < SHARED_LIN_BASE || H->depth) {
        wd_ct = 0xFFFFFFFFu;        /* in the program's code, DOS or the kernel */
        sched_hint.stuck = 0;
        return;
    }
    u32 now = vtd_ms_seen();
    if (wd_ct != H->ct_cur || wd_calls != H->vcalls) {
        wd_ct = H->ct_cur;
        wd_calls = H->vcalls;
        wd_since = now;
        wd_cad = sched_hint.cad;
        wd_told = 0;
        sched_hint.stuck = 0;
        return;
    }
    if (now - wd_since < WD_MS)
        return;
    if (!wd_told) {
        wd_told = 1;
        sched_hint.stuck = wd_ct + 1;
        kprintf("watchdog: thread %u has been in system code for %u s, at %x:%x; Ctrl+Alt+Del ends it\n",
                wd_ct, (now - wd_since) / 1000, r->cs, r->eip);
    }
    if (sched_hint.cad != wd_cad && (r->eflags & EFL_IF) && exc_push(r, EXC_KILL)) {
        kprintf("watchdog: thread %u ended by Ctrl+Alt+Del\n", wd_ct);
        wd_ct = 0xFFFFFFFFu;
        sched_hint.stuck = 0;
    }
}

static int user_range(uptr lin, u32 n);

/* the timer, while the client's VM runs: another thread, of any process,
 * gets the CPU after a quantum in the program's own code. So a program
 * that computes without waiting for messages does not stop the others,
 * and the work a thread has left after answering a message (31Bh) is
 * done at the latest then. */
void dpmi_preempt(struct regs *r, u32 now)
{
    if (!DOSHOST && H->active && vm_cur == dpmi_vm)
        watchdog(r);
    if (DOSHOST || !H->active || vm_cur != dpmi_vm || H->depth || (r->eflags & EFL_VM) || (r->cs & 3) != 3 ||
        !(r->eflags & EFL_IF))
        return;
    u32 eip = r->eip;
    /* Just back from the vendor API, at its RETF: the timer's interrupt,
     * held while the call ran, comes in here. A thread that calls the
     * kernel in a loop (Need for Speed II reads DirectInput while it waits
     * for its timer thread) is mostly found here, so where the RETF
     * returns to counts. */
    if ((r->cs & ~3) == (SEL_HOSTCODE & ~3) && eip == STUB_VENDOR + 2 && !sel_base((u16)r->ss) &&
        user_range(r->esp, 8))
        eip = *(u32 *)r->esp;
    if (eip < CLIENT_LIN_BASE || eip >= SHARED_LIN_BASE)
        return;
    if (now - H->ct_since < CT_QUANTUM) {
        /* before the quantum ends: only for a thread of a higher priority
         * whose wait just ended (its time came), as Windows lets a timer
         * thread in at once (WINMM's timer thread, ticking a game's clock
         * at 100 Hz, behind a main thread that computes) */
        struct ct *base = H->cts, *end = base + H->ct_top;
        u32 cp = base[H->ct_cur].prio;
        for (struct ct *t = base; t < end; t++)
            if (t->prio > cp && (t->state == CT_WAIT || t->state == CT_IOWAIT) &&
                ct_ready(t, &now)) {
                ct_switch(r, (u32)(t - base));
                return;
            }
        return;
    }
    int n = ct_next_prio(now);
    if (n >= 0)
        ct_switch(r, (u32)n);
    else
        H->ct_since = H->cts[H->ct_cur].ran_ms = now;  /* it goes on: a new quantum */
}

/* ------------------------------------------------- client exceptions */

/* What the host leaves on the faulting thread's stack for KERNEL32's
 * exception dispatcher (316h), and what 317h continues from. */
struct exc_block {
    u32 vec, err, cr2;
    u32 eax, ebx, ecx, edx, esi, edi, ebp, esp, eip, eflags;
    u32 cs, ss, ds, es, fs, gs;
};
#define EXC_FLAGS (EFL_CF | 0x4 | 0x10 | 0x40 | 0x80 | EFL_TF | 0x400 | EFL_OF | EFL_AC)

static int user_writable(uptr lin, u32 n);

/* lin..lin+n is mapped program memory (the boot stack is in the shared arena) */
static int user_range(uptr lin, u32 n)
{
    if (lin < CLIENT_LIN_BASE || lin + n < lin || lin + n > 0xC0000000u)
        return 0;
    for (uptr p = lin & ~0xFFFu; p < lin + n; p += 0x1000)
        if (!mm_user_access(p, 0))
            return 0;
    return 1;
}

/* the mapped range (user_range) can be written by the program */
static int user_writable(uptr lin, u32 n)
{
    for (uptr p = lin & ~0xFFFu; p < lin + n; p += 0x1000)
        if (!mm_user_access(p, 1))
            return 0;
    return 1;
}

#define EXC_NO_STACK 0x100u         /* in vec: delivered on the spare stack */

/* A fault in a thread of a Win32 program goes to KERNEL32's dispatcher,
 * on the thread's own stack: [ESP] a zero return address, [ESP+4] the
 * block's address, then the block. A thread whose stack cannot take it
 * (ESP is garbage, or the stack ran out) gets it on KERNEL32's spare
 * stack with EXC_NO_STACK set, and KERNEL32 ends its process there; one
 * thread at a time, until that thread has ended. 0: not ours to deliver. */
static int exc_deliver(struct regs *r)
{
    /* 1 (a single step or a debug register's breakpoint) and 3 (INT 3)
     * too: a debugger of the program sees them as exceptions */
    static const u8 ok[] = { 0, 1, 3, 4, 5, 6, 12, 13, 14, 16, 17, 19 };
    int known = 0;
    for (u32 i = 0; i < sizeof ok; i++)
        known |= r->vec == ok[i];
    return known && exc_push(r, r->vec);
}

/* exception vec (or EXC_KILL) for the current thread, at r */
static int exc_push(struct regs *r, u32 vec)
{
    if (!H->exc_eip || H->depth || (r->eflags & EFL_VM) || (r->cs & 3) != 3 || !H->cl.bits32 ||
        sel_base((u16)r->ss) || sel_base(H->exc_ds))
        return 0;
    u32 sp = (r->esp - sizeof(struct exc_block) - 8) & ~3u, flag = 0;
    if (!user_range(sp, sizeof(struct exc_block) + 8) || !user_writable(sp, sizeof(struct exc_block) + 8)) {
        sp = (H->exc_spare - sizeof(struct exc_block) - 8) & ~3u;
        if (!H->exc_spare || H->exc_spare_ct >= 0 || !user_range(sp, sizeof(struct exc_block) + 8))
            return 0;               /* nowhere to deliver: the whole client ends */
        H->exc_spare_ct = (int)H->ct_cur;
        flag = EXC_NO_STACK;
    }
    struct exc_block *b = (struct exc_block *)(sp + 8);
    b->vec = vec | flag; b->err = vec == EXC_KILL ? 0 : r->err; b->cr2 = vec == 14 ? fault_addr : 0;
    b->eax = r->eax; b->ebx = r->ebx; b->ecx = r->ecx; b->edx = r->edx;
    b->esi = r->esi; b->edi = r->edi; b->ebp = r->ebp; b->esp = r->esp;
    b->eip = r->eip; b->eflags = r->eflags;
    b->cs = r->cs; b->ss = r->ss; b->ds = r->ds; b->es = r->es; b->fs = r->fs; b->gs = r->gs;
    ((u32 *)sp)[0] = 0;
    ((u32 *)sp)[1] = (u32)b;
    r->esp = sp;
    r->eip = H->exc_eip;
    r->cs = H->exc_cs;
    r->ds = r->es = H->exc_ds;
    if (H->cts[H->ct_cur].fs)
        r->fs = H->cts[H->ct_cur].fs;
    r->eflags &= ~(EFL_TF | 0x400u | EFL_AC);
    return 1;
}

/* Vendor API functions 300h and up (EAX), from KERNEL32:
 *   300h  new address space: EAX = 0 and EBX = its id, or EAX = 8
 *   301h  switch to address space EBX
 *   302h  free address space EBX (not the current one)
 *   303h  EBX = the current address space
 *   304h  shared memory of EBX bytes: EBX = address, ESI = DPMI handle
 *         (free it with INT 31h AX=0502h); ECX bit 0 = not committed
 *   305h  commit (EDX = 1) or decommit (EDX = 0) the pages of ECX bytes
 *         at EBX, inside one memory block: EAX = 0, or 8 when there is
 *         no memory to commit them. A block of INT 31h AX=0504h with EDX
 *         bit 0 clear, or of 304h with ECX bit 0 set, starts uncommitted:
 *         its pages still read as zero when touched, but only committed
 *         ones are sure to get memory; a touch that finds none is a page
 *         fault of the program. Decommitted pages give their memory back.
 *   306h-308h  pages read from a file when first touched (kernel/fmap.c)
 *   322h  VirtualQuery within a block: EBX = page address, ECX = page
 *         count. Return the length of the first run in ECX and whether
 *         it is committed in EDX. No page is faulted in.
 *   324h  ReadProcessMemory / WriteProcessMemory: ECX bytes between
 *         address space EBX and the caller's; EDX = 0: from ESI in EBX
 *         to EDI in the caller's, EDX = 1: from ESI in the caller's to
 *         EDI in EBX. Program memory below the kernel only, as ring 3
 *         reaches it (a write needs a writable page). EAX = 0 and ECX =
 *         the bytes copied, which stop at the first page that is not
 *         there; EAX = 87 for a bad address space
 * and threads (r is the caller's frame just after the vendor stub's INT):
 *   310h  new thread in address space EDX (-1: the current one), running:
 *         CS:EIP = the caller's CS:EBX, ESP = ECX, FS = ESI, EAX = EDI,
 *         the other selectors as the caller's; EBX = its id (EAX = 0), or EAX = 8
 *   311h  the current thread ends (does not return)
 *   312h  yield to the next thread that runs (any address space); EAX = 1
 *         when the round has passed thread 0 or no other runs (the caller
 *         may rest the CPU then), else 0
 *   313h  EBX = the current thread
 *   314h  end thread EBX (not the current one)
 *   315h  thread EBX runs (ECX = 1) or is suspended (ECX = 0)
 *   316h  exception dispatcher: EBX = its offset in the caller's CS, 0 = off;
 *         the caller's DS is its data and the caller's FS the calling
 *         thread's; ECX = the top of a spare stack, or 0 (see exc_deliver)
 *   317h  continue at the context in the struct exc_block at DS:EBX:
 *         general registers, EIP, ESP and the arithmetic flags; the
 *         selectors are the dispatcher's (does not return)
 *   318h  wait for messages until woken, a time or an interrupt (see there)
 *   319h  wake waiting thread EBX (-1: all)
 *   31Ah  wake thread EBX, switch to it and wait (EDX = ms) as 318h
 *   31Bh  wake waiting thread EBX and switch to it; the caller stays ready
 *   31Ch  EBX = the address of the scheduler's hint page (struct
 *         sched_hint, read only), shared by all address spaces.
 *         ECX and EDX = CPUID.1 signature and feature bits from the
 *         loader (both zero without CPUID). When
 *         312h finds no other thread that can run, it leaves the caller's
 *         id + 1 in alone and the first wake time of the waiting threads
 *         in due. Until something else happens (another vendor call that
 *         changes threads, a hardware interrupt but the timer) the
 *         caller's next 312h would find the same as long as due is more
 *         than slack ms after ms: KERNEL32 does not make it then.
 *   31Dh  thread EBX gets priority ECX (1-31, 8 normal: Win32's levels),
 *         which decides who runs when a quantum ends (see MAX_CT)
 *   309h  the registers of thread EBX (not the caller) to (ECX = 0) or
 *         from (ECX = 1) the struct exc_block at DS:EDX (KERNEL32's
 *         GetThreadContext / SetThreadContext of a suspended thread).
 *         Writing sets the general registers, EIP, ESP and the flags of
 *         EXC_FLAGS; the segment registers stay
 *   31Eh  INT 21h from 16-bit code segments of the current address space
 *         goes to CX:EDX (CX = 0: as everyone's), before the vectors of
 *         0205h: W16HOST translates the DOS calls of Win16 DLLs there, as
 *         KRNL386 does on Windows (our choice: per address space) */

/* vendor calls that change no thread: the hint stays */
#define HINT_KEEPS(fn) ((fn) == 0x312 || (fn) == 0x313 || (fn) == 0x31C)

static void as_vendor_call(struct regs *r)
{
    u32 a = r->ebx;
    H->vcalls++;                    /* the watchdog: the thread is not stuck */
    if (!HINT_KEEPS(r->eax))
        sched_hint.alone = 0;
    switch (r->eax) {
    case 0x310: {
        u32 as = r->edx == 0xFFFFFFFFu ? H->cur_as : r->edx;
        u32 n = 1;
        while (n < H->ct_cap && H->cts[n].state != CT_FREE)
            n++;
        if (!GROW(H->cts, H->ct_cap, n + 1, MAX_CT) || as >= H->as_cap || !H->as_tab[as].used) { r->eax = 8; return; }
        struct ct *t = &H->cts[n];
        memset(t, 0, sizeof *t);
        t->regs = *r;
        t->regs.cs = *(u32 *)sel_ptr((u16)r->ss, r->esp + 4) & 0xFFFF;   /* the caller's, under the stub */
        t->regs.eip = r->ebx;
        t->regs.esp = r->ecx;
        t->regs.fs = r->esi;
        t->fs = (u16)r->esi;
        t->regs.gs = 0;
        t->regs.eax = r->edi;
        t->regs.ebx = t->regs.ecx = t->regs.edx = t->regs.esi = t->regs.edi = t->regs.ebp = 0;
        t->regs.eflags = (r->eflags & ~(EFL_TF | EFL_CF)) | EFL_IF;
        t->as = as;
        t->state = CT_RUN;
        t->prio = H->cts[H->ct_cur].prio;     /* KERNEL32 sets it (31Dh) */
        t->ran_ms = vtd_ms_seen();
        if (n >= H->ct_top)
            H->ct_top = n + 1;
        r->ebx = n;
        r->eax = 0;
        return;
    }
    case 0x311: {
        int n = ct_next_any(0, NULL, 1);
        if (n < 0) break;               /* the last one ends with the client */
        if (H->exc_spare_ct == (int)H->ct_cur)
            H->exc_spare_ct = -1;
        H->cts[H->ct_cur].state = CT_FREE;
        ct_switch(r, (u32)n);
        return;
    }
    case 0x312: {
        int w = 1, n = ct_next(0, &w);
        r->eax = (u32)w;
        if (n >= 0) {
            ct_switch(r, (u32)n);
            return;
        }
        sched_hint.due = ct_first_due();
        sched_hint.alone = H->ct_cur + 1;
        return;
    }
    case 0x31C: {
        int b = block_new();
        u32 lin = b < 0 ? 0 : shared_take(1);
        if (!lin || !mm_map_user(lin, V2P(&sched_hint), 0)) { r->eax = 8; return; }
        H->blocks[b].lin = lin; H->blocks[b].size = 4096; H->blocks[b].npages = 1;
        H->blocks[b].used = 1; H->blocks[b].phys_map = 1; H->blocks[b].pinned = 0; H->blocks[b].as = AS_SHARED;
        r->ebx = lin;
        r->ecx = boot.has_cpuid ? boot.cpu_sig : 0;
        r->edx = boot.has_cpuid ? boot.cpu_features : 0;
        r->eax = 0;
        return;
    }
    case 0x318: {
        /* wait for messages: EBX = ms to wake after (NO_DUE: none),
         * ECX bit 0 = wake on a hardware interrupt, bit 1 = the same wait
         * goes on (keeps its time and what it has seen), bit 2 = wake
         * when Ctrl+Alt+Del's count (hint page) is no longer EDX (the
         * Close Program thread; arms the kernel's Ctrl+Alt+Del, 415h), bit
         * 3 = when the APM events' count (hint page) is no longer EDX
         * (USER32's power thread, apm.c). EAX = 0 when
         * another thread woke it, 2 when its time or an interrupt did, 1
         * when no thread can run now (the caller rests the CPU and calls
         * again) */
        struct ct *t = &H->cts[H->ct_cur];
        u32 now = NO_DUE;
        if ((r->ecx & 2) && t->state == CT_RUN) {   /* woken meanwhile */
            r->eax = t->woke;
            return;
        }
        if (!(r->ecx & 2) || t->state != CT_WAIT) {
            t->wake_irqs = irq_events;
            /* One timestamp for setting the deadline and choosing who runs. */
            if (r->ebx != NO_DUE)
                now = vtd_ms();
            t->wake_ms = r->ebx == NO_DUE ? NO_DUE : now + r->ebx;
        }
        t->wake_input = r->ecx & 1;
        t->wake_cad = (r->ecx >> 2) & 1;
        if (t->wake_cad) {
            t->cad_seen = r->edx;
            input_cad_armed = 1;    /* the kernel takes Ctrl+Alt+Del from now on */
        }
        t->wake_power = (r->ecx >> 3) & 1;
        if (t->wake_power) {
            t->power_seen = r->edx;
            apm_armed = 1;          /* the power thread answers the BIOS's requests */
        }
        t->state = CT_WAIT;
        if (ct_ready(t, &now)) {
            r->eax = t->woke;
            return;
        }
        int n = ct_next_wait(now);
        r->eax = 1;                     /* still waiting, nothing else runs */
        if (n >= 0)
            ct_switch(r, (u32)n);       /* back here once it is woken */
        return;
    }
    case 0x31A: {
        /* send: wake thread EBX, give it the CPU at once and wait as 318h
         * does (EDX = ms, by the clock as last seen: a guard, not a
         * timer) until a thread wakes this one. With 31Bh a message sent
         * to another process and its answer cost one trip each, and the
         * receiver's other work waits its turn. */
        struct ct *t = &H->cts[H->ct_cur];
        int n = -1;
        t->wake_irqs = irq_events;
        t->wake_ms = r->edx == NO_DUE ? NO_DUE : vtd_ms_seen() + r->edx;
        t->wake_input = 0;
        t->wake_cad = 0;
        t->wake_power = 0;
        t->state = CT_WAIT;
        if (a < H->ct_cap && a != H->ct_cur) {
            if (H->cts[a].state == CT_WAIT) {
                H->cts[a].state = CT_RUN;
                H->cts[a].woke = 0;
                H->cts[a].regs.eax = 0;
            }
            if (H->cts[a].state == CT_RUN)
                n = (int)a;
        }
        if (n < 0)
            n = ct_next(0, NULL);
        r->eax = 1;                     /* as 318h: nothing else runs */
        if (n >= 0)
            ct_handoff(r, (u32)n);
        return;
    }
    case 0x31B:
        /* reply: wake thread EBX if it waits and give it the CPU at once;
         * this one stays ready to run */
        r->eax = 0;
        if (a < H->ct_cap && a != H->ct_cur && H->cts[a].state == CT_WAIT) {
            H->cts[a].state = CT_RUN;
            H->cts[a].woke = 0;
            H->cts[a].regs.eax = 0;
            ct_handoff(r, a);
        }
        return;
    case 0x319:                     /* wake thread EBX, or every waiting one (-1) */
        if (a == 0xFFFFFFFFu)
            ct_wake_all(H);
        else if (a < H->ct_top)
            ct_wake(H, a);
        r->eax = 0;
        return;
    case 0x313:
        r->ebx = H->ct_cur;
        r->eax = 0;
        return;
    case 0x31F:
        /* the multimedia timers' resolution (WINMM: timeBeginPeriod, its
         * timers): EBX = ms the PIT should tick at most, 0 = none. Windows
         * 98 speeds the timer up the same way; the scheduler sees a thread
         * whose wait ended only at a tick (dpmi_preempt) */
        if (DOSHOST || r->ebx > 55)
            break;
        mm_period = r->ebx ? r->ebx * 1193u : 0;
        vtd_recalc();
        r->eax = 0;
        return;
    case 0x31E:
        H->as_tab[H->cur_as].i21_sel = LO16(r->ecx) ? (u16)(LO16(r->ecx) | 3) : 0;
        H->as_tab[H->cur_as].i21_off = r->edx;
        r->eax = 0;
        return;
    case 0x309: {
        struct exc_block *b = (struct exc_block *)sel_ptr((u16)r->ds, r->edx);
        if (a >= H->ct_cap || a == H->ct_cur || H->cts[a].state == CT_FREE ||
            !user_range((uptr)b, sizeof *b) || (r->ecx == 0 && !user_writable((uptr)b, sizeof *b)))
            break;
        struct regs *t = &H->cts[a].regs;
        /* A thread that waits in a vendor call is at the stub's RETF: its
         * context is where that returns to, as the program sees it (the
         * far return address on its flat stack). A new context there puts
         * a new return address below the new stack pointer. */
        int in_call = (t->cs & ~3) == (SEL_HOSTCODE & ~3) && t->eip == STUB_VENDOR + 2 &&
                      !sel_base((u16)t->ss) && user_range(t->esp, 8);
        if (r->ecx == 0) {
            b->vec = b->err = b->cr2 = 0;
            b->eax = t->eax; b->ebx = t->ebx; b->ecx = t->ecx; b->edx = t->edx;
            b->esi = t->esi; b->edi = t->edi; b->ebp = t->ebp; b->esp = t->esp;
            b->eip = t->eip; b->eflags = t->eflags;
            b->cs = t->cs; b->ss = t->ss; b->ds = t->ds; b->es = t->es; b->fs = t->fs; b->gs = t->gs;
            if (in_call) {
                b->eip = *(u32 *)t->esp;
                b->cs = *(u32 *)(t->esp + 4) & 0xFFFF;
                b->esp = t->esp + 8;
            }
        } else {
            u32 esp = b->esp, eip = b->eip;
            if (in_call) {
                /* the code selector the context names (the program may
                 * have written over the old frame by now) */
                u32 cs = (b->cs & 3) == 3 && b->cs > 3 ? b->cs : *(u32 *)(t->esp + 4);
                if (esp < 8 || !user_writable(esp - 8, 8))
                    break;
                esp -= 8;
                *(u32 *)esp = eip;
                *(u32 *)(esp + 4) = cs;
                eip = t->eip;
            }
            t->eax = b->eax; t->ebx = b->ebx; t->ecx = b->ecx; t->edx = b->edx;
            t->esi = b->esi; t->edi = b->edi; t->ebp = b->ebp; t->esp = esp;
            t->eip = eip;
            t->eflags = (t->eflags & ~EXC_FLAGS) | (b->eflags & EXC_FLAGS) | EFL_IF;
        }
        r->eax = 0;
        return;
    }
    case 0x31D:
        if (a >= H->ct_cap || H->cts[a].state == CT_FREE || r->ecx < 1 || r->ecx > 31) break;
        H->cts[a].prio = (u8)r->ecx;
        r->eax = 0;
        return;
    case 0x314:
        if (a >= H->ct_cap || a == H->ct_cur || H->cts[a].state == CT_FREE) break;
        if (H->exc_spare_ct == (int)a)
            H->exc_spare_ct = -1;
        H->cts[a].state = CT_FREE;
        r->eax = 0;
        return;
    case 0x315:
        if (a >= H->ct_cap || H->cts[a].state == CT_FREE) break;
        H->cts[a].state = r->ecx ? CT_RUN : CT_SUSPENDED;
        r->eax = 0;
        if (a == H->ct_cur && !r->ecx) {   /* suspends itself: on to another */
            int n = ct_next_any(0, NULL, 1);
            if (n >= 0)
                ct_switch(r, (u32)n);
            else
                H->cts[a].state = CT_RUN;
        }
        return;
    case 0x316:
        H->exc_spare = r->ecx;
        H->exc_eip = r->ebx;
        H->exc_cs = (u16)(*(u32 *)sel_ptr((u16)r->ss, r->esp + 4) | 3);
        H->exc_ds = (u16)r->ds;
        H->cts[H->ct_cur].fs = (u16)r->fs;
        r->eax = 0;
        return;
    case 0x317: {
        const struct exc_block *b = (const struct exc_block *)sel_ptr((u16)r->ds, r->ebx);
        if (!H->exc_eip || !user_range((uptr)b, sizeof *b))
            break;
        r->eax = b->eax; r->ebx = b->ebx; r->ecx = b->ecx; r->edx = b->edx;
        r->esi = b->esi; r->edi = b->edi; r->ebp = b->ebp;
        r->eip = b->eip;
        r->esp = b->esp;
        r->eflags = (r->eflags & ~EXC_FLAGS) | (b->eflags & EXC_FLAGS) | EFL_IF;
        r->cs = H->exc_cs;
        r->ss = r->ds = r->es = H->exc_ds;
        return;
    }
    case 0x300:
        a = as_new();
        r->eax = a ? 0 : 8;
        r->ebx = a;
        return;
    case 0x301:
        if (a >= H->as_cap || !H->as_tab[a].used) break;
        as_switch(a);
        r->eax = 0;
        return;
    case 0x320: case 0x321:
        dosrun_vendor(r);
        return;
    case 0x302:
        if (!a || a >= H->as_cap || !H->as_tab[a].used || a == H->cur_as) break;
        as_drop(a);
        r->eax = 0;
        return;
    case 0x303:
        r->ebx = H->cur_as;
        r->eax = 0;
        return;
    case 0x304: {
        u32 lin, h = (u32)mem_alloc_at(a, 1, !(r->ecx & 1), &lin);
        if (!h) { r->eax = 8; return; }
        r->ebx = lin;
        r->esi = h;
        r->eax = 0;
        return;
    }
    case 0x323: {
        /* VirtualQuery: the block of the running address space (or the
         * shared arena) that holds address EBX: EDX 1, EBX its start, ECX
         * its bytes; none: EDX 0, EBX the page, ECX the free bytes from
         * there up to the next block (or the end of the arena) */
        u32 p = a & ~0xFFFu, next = a >= SHARED_LIN_BASE ? SHARED_LIN_END : CLIENT_LIN_END;
        if (a < CLIENT_LIN_BASE || DOSHOST) break;
        for (int b = 0; b < H->blocks_top; b++) {
            struct blk *k = &H->blocks[b];
            if (!k->used || (k->as != AS_SHARED && k->as != H->cur_as))
                continue;
            if (p >= k->lin && (p - k->lin) / 4096 < k->npages) {
                r->ebx = k->lin;
                r->ecx = k->npages * 4096;
                r->edx = 1;
                r->eax = 0;
                return;
            }
            if (k->lin > p && k->lin < next)
                next = k->lin;
        }
        r->ebx = p;
        r->ecx = next - p;
        r->edx = 0;
        r->eax = 0;
        return;
    }
    case 0x324:
        if (DOSHOST || a >= H->as_cap || !H->as_tab[a].used)
            break;
        r->ecx = as_copy(a, r->esi, r->edi, r->ecx, r->edx & 1);
        r->eax = 0;
        return;
    case 0x322: {
        u32 n = r->ecx, on = 0;
        if ((a & 0xFFF) || !n || DOSHOST || !block_holds(a, n)) break;
        n = mm_commit_run(a, n, &on);
        if (!n) break;
        r->ecx = n;
        r->edx = on;
        r->eax = 0;
        return;
    }
    case 0x306: case 0x307: {
        u32 n = r->ecx;
        if ((a & 0xFFF) || !n || n > CLIENT_LIN_END / 4096 || DOSHOST || !block_holds(a, n)) break;
        fmap_vendor(r, a, n);
        return;
    }
    case 0x308:
        fmap_vendor(r, 0, 0);
        return;
    case 0x305: {
        u32 lin = a & ~0xFFFu, n = ((a & 0xFFF) + r->ecx + 4095) / 4096;
        if (!r->ecx || (a & 0xFFF) + r->ecx < r->ecx || !block_holds(lin, n)) break;
        if (!(r->edx & 1)) {
            if (lin >= SHARED_DYN_BASE && dpmi_video_client())
                dpmi_video_forget(lin, n);
            mm_decommit(lin, n);
        } else if (!mm_commit(lin, n, KERNEL_SPARE) &&
                 (!swap_prepare_for(n + KERNEL_SPARE) || !mm_commit(lin, n, KERNEL_SPARE))) {
            r->eax = 8;
            return;
        }
        r->eax = 0;
        return;
    }
    }
    r->eax = 87;
}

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

/* INT 10h AX=4F0Ah BL=00h that the BIOS did not answer: ours, into the
 * real-mode call structure at s (ES:DI = table, CX = its length) */
static void vbe_pm_answer(uptr s)
{
    if (!vbe_pm_lin) {
        uptr a = vmm_global_v86(sizeof vbe_pm);
        if (a)
            for (u32 i = 0; i < sizeof vbe_pm; i++)
                poke8(a + i, vbe_pm[i]);
        vbe_pm_lin = a ? a : 1;
        if (a)
            kprintf("dpmi: VBE protected-mode interface from the kernel at %x\n", a);
    }
    if (vbe_pm_lin == 1)
        return;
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
    poke32(s, v->edi); poke32(s + 4, v->esi); poke32(s + 8, v->ebp);
    poke32(s + 16, v->ebx); poke32(s + 20, v->edx);
    poke32(s + 24, v->ecx); poke32(s + 28, v->eax);
    poke16(s + 32, (u16)v->eflags);
    poke16(s + 34, (u16)v->v86_es); poke16(s + 36, (u16)v->v86_ds);
    poke16(s + 38, (u16)v->v86_fs); poke16(s + 40, (u16)v->v86_gs);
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
    uptr sw = sel_ptr((u16)r->ss, dpmi_ss_big((u16)r->ss) ? r->esp : LO16(r->esp));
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
    if (DOSHOST && i10_seg && fn != 0x0301 &&
        (fn == 0x0300 ? vec == 0x10 : cs == peek16(0x42) && ip == peek16(0x40))) {
        cs = i10_seg;
        ip = i10_off;
        if ((u16)r->eax == 0x4F0A && !(u8)r->ebx)
            H->ctxs[H->depth - 1].arg = 0x4F0A;
    }
    if (handed_over() && fn != 0x0301 && (fn == 0x0300 ? vec == 0x10 : cs == peek16(0x42) && ip == peek16(0x40)) &&
        (u16)r->eax == 0x4F09 && !((u8)r->ebx & 0x7F))
        H->ctxs[H->depth - 1].arg = 0x4F09;
    r->cs = cs;
    r->eip = ip;
    r->eflags = (r->eflags & ~(EFL_IF | EFL_TF)) | (fn == 0x0300 ? 0 : (fl & EFL_IF));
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
    /* long file names (DJGPP's transfer buffer): done by the kernel */
    if (fn == 0x0300 && vec == 0x21 && (r->eax & 0xFF00) == 0x7100)
        lfn_int21_entry(r);
    else if (fn == 0x0300 && vec == 0x21)
        winx_int21_entry(r);        /* a Windows program from a DOS VM */
}

/* ------------------------------------------------------- DOS memory */

static void done_dosalloc(struct regs *r, const struct regs *v, struct ctx *c)
{
    if (v->eflags & EFL_CF) {
        SET16(r->eax, v->eax);
        SET16(r->ebx, v->ebx);
        set_cf(r, 1);
        return;
    }
    u16 seg = (u16)v->eax;
    u16 sel = new_sel((u32)seg << 4, c->arg * 16 - 1, 0xF2, 0);
    SET16(r->eax, seg);
    SET16(r->edx, sel);
    set_cf(r, 0);
}

static void done_dosfree(struct regs *r, const struct regs *v, struct ctx *c)
{
    if (v->eflags & EFL_CF) {
        SET16(r->eax, v->eax);
        set_cf(r, 1);
        return;
    }
    free_client_sel(r, (u16)c->arg);
    set_cf(r, 0);
}

static void done_dosresize(struct regs *r, const struct regs *v, struct ctx *c)
{
    if (v->eflags & EFL_CF) {
        SET16(r->eax, v->eax);
        SET16(r->ebx, v->ebx);
        set_cf(r, 1);
        return;
    }
    u64 *d = sel_desc((u16)(c->arg >> 16));
    if (d)
        *d = seg_desc(desc_base(*d), (c->arg & 0xFFFF) * 16 - 1, 0xF2, 0);
    set_cf(r, 0);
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
    uptr p = sel_ptr((u16)r->ds, r->esi);
    u32 k = 0;
    while (k < sizeof msdos && peek8(p + k) == (u8)msdos[k])
        k++;
    if (k == sizeof msdos && DOSHOST) {
        /* Windows' "MS-DOS" extensions, which Borland's RTM.EXE (16-bit
         * DPMI programs) and 32RTM look for: an entry point whose
         * function 0100h gives a selector for the LDT */
        r->eax &= ~0xFFu;
        r->es = H->cl.bits32 || !sel_host16 ? SEL_HOSTCODE : sel_host16;
        r->edi = STUB_MSDOS;
        return 1;
    }
    if (handed_over() || DOSHOST)
        return 0;                   /* a DOS program (the desktop out, or in a DOS VM): not for it */
    if (dpmi_trace)
        kprintf("dpmi: vendor API %c%c%c%c%c%c\n", peek8(p), peek8(p + 1), peek8(p + 2), peek8(p + 3), peek8(p + 4), peek8(p + 5));
    for (u32 i = 0; i < sizeof name; i++)
        if (peek8(p + i) != (u8)name[i])
            return 0;
    r->eax &= ~0xFFu;
    r->es = SEL_HOSTCODE;
    r->edi = STUB_VENDOR;
    return 1;
}

/* ------------------------------------------------------------ INT 31h */

static void int31(struct regs *r)
{
    u32 fn = LO16(r->eax);
    u64 *d;
    u32 v;
    set_cf(r, 0);
    /* calls that reach DOS wait while another VM is inside it */
    if (fn >= 0x0100 && fn <= 0x0102 &&
        vm_dos_gate(r, fn == 0x0100 ? 0x48 : fn == 0x0101 ? 0x49 : 0x4A, 2))
        return;
    if (fn == 0x0300 && (u8)r->ebx == 0x21 && vm_count > 1 &&
        vm_dos_gate(r, peek8(sel_ptr((u16)r->es, rd(r, r->edi)) + 29), 2))
        return;
    if (dpmi_trace)
        kprintf("int31 %x bx=%x cx=%x dx=%x\n", fn, LO16(r->ebx), LO16(r->ecx), LO16(r->edx));
    switch (fn) {
    case 0x0000: {                  /* allocate LDT descriptors */
        int i = ldt_alloc(LO16(r->ecx) ? LO16(r->ecx) : 1);
        if (i < 0) err(r, 0x8011); else SET16(r->eax, LDT_SEL((u32)i));
        break;
    }
    case 0x0001:
        if (!free_client_sel(r, (u16)r->ebx)) { err(r, 0x8022); break; }
        /* a descriptor of 0002h is not meant to be freed; when one is,
         * 0002h must not hand the freed selector out again */
        for (u32 i = 0; i < H->nseg_cache; i++)
            if (LDT_IDX(H->seg_cache_sel[i]) == LDT_IDX(r->ebx & 0xFFFF)) {
                H->seg_cache_seg[i] = H->seg_cache_seg[H->nseg_cache - 1];
                H->seg_cache_sel[i] = H->seg_cache_sel[--H->nseg_cache];
                break;
            }
        break;
    case 0x0002: {                  /* real-mode segment to descriptor */
        u16 sel = seg_sel((u16)r->ebx);
        if (!sel) err(r, 0x8011); else SET16(r->eax, sel);
        break;
    }
    case 0x0003: SET16(r->eax, 8); break;
    case 0x0006:
        if (!(d = sel_desc((u16)r->ebx))) { err(r, 0x8022); break; }
        v = desc_base(*d);
        SET16(r->ecx, HI16(v));
        SET16(r->edx, v);
        break;
    case 0x0007:
        if (!(d = sel_desc((u16)r->ebx))) { err(r, 0x8022); break; }
        v = PAIR(r->ecx, r->edx);
        *d = (*d & 0x00FFFF000000FFFFull) | ((u64)(v & 0xFFFFFF) << 16) | ((u64)(v >> 24) << 56);
        break;
    case 0x0008:
        if (!(d = sel_desc((u16)r->ebx))) { err(r, 0x8022); break; }
        v = PAIR(r->ecx, r->edx);
        if (v > 0xFFFFF) {
            if ((v & 0xFFF) != 0xFFF) { err(r, 0x8021); break; }
            v >>= 12;
            *d |= 1ull << 55;
        } else {
            *d &= ~(1ull << 55);
        }
        *d = (*d & ~0x000F00000000FFFFull) | (v & 0xFFFF) | ((u64)((v >> 16) & 0xF) << 48);
        break;
    case 0x0009: {                  /* access rights: CL = access, CH = G/D/AVL */
        if (!(d = sel_desc((u16)r->ebx))) { err(r, 0x8022); break; }
        u64 n = (*d & ~(0xFFull << 40) & ~(0xDull << 52)) |
                ((u64)(r->ecx & 0xFF) << 40) | ((u64)((r->ecx >> 12) & 0xD) << 52);
        if (!desc_ok(n)) { err(r, 0x8021); break; }
        *d = n;
        break;
    }
    case 0x000A: {                  /* data alias of a code descriptor */
        if (!(d = sel_desc((u16)r->ebx))) { err(r, 0x8022); break; }
        int i = ldt_alloc(1);
        if (i < 0) { err(r, 0x8011); break; }
        H->ldt[i] = (*d & ~(0xFFull << 40)) | (0xF2ull << 40);
        SET16(r->eax, LDT_SEL((u32)i));
        break;
    }
    case 0x000B:
        if (!(d = sel_desc((u16)r->ebx))) { err(r, 0x8022); break; }
        v = sel_ptr((u16)r->es, rd(r, r->edi));
        poke32(v, (u32)*d);
        poke32(v + 4, (u32)(*d >> 32));
        break;
    case 0x000C: {
        if (!(d = sel_desc((u16)r->ebx))) { err(r, 0x8022); break; }
        v = sel_ptr((u16)r->es, rd(r, r->edi));
        u64 n = peek32(v) | ((u64)peek32(v + 4) << 32);
        if (!desc_ok(n)) { err(r, 0x8021); break; }
        *d = n;
        break;
    }
    case 0x000D: {                  /* allocate specific LDT descriptor BX (one of the first 16) */
        u32 i = LDT_IDX(r->ebx & 0xFFFF);
        if (!(r->ebx & 4) || !i || i >= LDT_SPECIFIC) { err(r, 0x8022); break; }
        if (H->ldt_used[i]) { err(r, 0x8011); break; }
        H->ldt_used[i] = LDT_CLIENT;
        H->ldt[i] = seg_desc(0, 0, 0xF2, 0x4);
        break;
    }
    case 0x0100:                    /* allocate DOS memory, BX paragraphs */
        dos_call(r, 0x48, done_dosalloc, LO16(r->ebx), 0);
        break;
    case 0x0101:
        if (!(d = sel_desc((u16)r->edx))) { err(r, 0x8022); break; }
        dos_call(r, 0x49, done_dosfree, LO16(r->edx), (u16)(desc_base(*d) >> 4));
        break;
    case 0x0102:
        if (!(d = sel_desc((u16)r->edx))) { err(r, 0x8022); break; }
        dos_call(r, 0x4A, done_dosresize, (LO16(r->edx) << 16) | LO16(r->ebx),
                 (u16)(desc_base(*d) >> 4));
        break;
    case 0x0200:                    /* get real-mode vector */
        SET16(r->ecx, peek16((r->ebx & 0xFF) * 4u + 2));
        SET16(r->edx, peek16((r->ebx & 0xFF) * 4u));
        break;
    case 0x0201: {
        u32 n = r->ebx & 0xFF;
        if (!H->rmvec_saved[n]) {
            H->rmvec_orig[n][0] = peek16(n * 4 + 2);
            H->rmvec_orig[n][1] = peek16(n * 4);
            H->rmvec_saved[n] = 1;
        }
        poke16(n * 4, (u16)r->edx);
        poke16(n * 4 + 2, (u16)r->ecx);
        break;
    }
    case 0x0202: {                  /* get exception handler BL */
        u32 n = r->ebx & 0xFF;
        if (n >= N_EXC) { err(r, 0x8021); break; }
        SET16(r->ecx, H->exc_hsel[n] ? H->exc_hsel[n] : SEL_HOSTCODE);
        v = H->exc_hsel[n] ? H->exc_hoff[n] : STUB_EXC + n * 4;
        r->edx = H->cl.bits32 ? v : (r->edx & 0xFFFF0000u) | LO16(v);
        break;
    }
    case 0x0203: {                  /* set exception handler BL to CX:(E)DX */
        u32 n = r->ebx & 0xFF, off = rd(r, r->edx);
        if (n >= N_EXC) { err(r, 0x8021); break; }
        int host = (LO16(r->ecx) & ~3) == (SEL_HOSTCODE & ~3) && off == STUB_EXC + n * 4;
        H->exc_hsel[n] = host ? 0 : LO16(r->ecx) | 3;
        H->exc_hoff[n] = host ? 0 : off;
        break;
    }
    case 0x0204:
        SET16(r->ecx, H->pmvec_sel[r->ebx & 0xFF]);
        r->edx = H->cl.bits32 ? H->pmvec_off[r->ebx & 0xFF] : (r->edx & 0xFFFF0000u) | LO16(H->pmvec_off[r->ebx & 0xFF]);
        break;
    case 0x0205:
        H->pmvec_sel[r->ebx & 0xFF] = LO16(r->ecx) | 3;
        H->pmvec_off[r->ebx & 0xFF] = rd(r, r->edx);
        break;
    case 0x0300: case 0x0301: case 0x0302:
        rm_call(r, fn);
        break;
    case 0x0303:                    /* real-mode callback (UPCALLS) */
        if (!UPCALLS) { err(r, 0x8001); break; }
        rmcb_alloc(r);
        break;
    case 0x0304:
        if (!UPCALLS) { err(r, 0x8001); break; }
        rmcb_free(r);
        break;
    case 0x0305:                    /* no state to save */
        SET16(r->eax, 0);
        SET16(r->ebx, ret_seg);
        SET16(r->ecx, (u16)(ret_off + 2));  /* the stub's RETF */
        /* a 16-bit client calls it with a 16-bit far call: the RETF in the
         * 16-bit view of the stubs page (Borland's RTM.EXE) */
        SET16(r->esi, H->cl.bits32 || !sel_host16 ? SEL_HOSTCODE : sel_host16);
        r->edi = STUB_RETF;
        break;
    case 0x0306:                    /* raw mode switch addresses */
        SET16(r->ebx, raw_seg);
        SET16(r->ecx, raw_off);
        SET16(r->esi, SEL_HOSTCODE);
        r->edi = STUB_RAW;
        break;
    case 0x0400:
        SET16(r->eax, 0x005A);
        SET16(r->ebx, 0x0001 | 0x0004); /* 32-bit, V86 mode */
        r->ecx = (r->ecx & ~0xFFu) | (boot.has_cpuid ? ((boot.cpu_sig >> 8) & 0xF) : 4);
        SET16(r->edx, ((u32)vpic_vector(0) << 8) | vpic_vector(8));
        break;
    case 0x0500: {                  /* free memory information */
        uptr p = sel_ptr((u16)r->es, rd(r, r->edi));
        /* what can be allocated counts the swap file's free room (the
         * desktop's pages make way, mem_alloc_at) */
        u32 avail = swap_used() || mm_overcommitted() ? mm_commit_frames() : mm_free_frames() + swap_free_pages();
        u32 freep = avail > 64 ? avail - 64 : 0;
        for (u32 i = 0; i < 48; i += 4)
            poke32(p + i, 0xFFFFFFFFu);
        poke32(p, freep * 4096);
        poke32(p + 4, freep);
        poke32(p + 8, freep);
        poke32(p + 0x0C, (CLIENT_LIN_END - CLIENT_LIN_BASE) / 4096);
        poke32(p + 0x10, mm_free_frames());
        poke32(p + 0x14, mm_phys_free_frames() > 64 ? mm_phys_free_frames() - 64 : 0);
        poke32(p + 0x18, mm_total_frames());
        poke32(p + 0x1C, (CLIENT_LIN_END - LIN_NEXT) / 4096);
        poke32(p + 0x20, swap_total_pages());   /* the paging file */
        poke32(p + 0x24, swap_free_pages());    /* ours: its free pages */
        poke32(p + 0x28, fmap_pages_read());    /* ours: pages read from programs' files */
        poke32(p + 0x2C, swap_dropped());       /* ours: of them, clean copies given up */
        break;
    }
    case 0x0501: {
        u32 lin, h = (u32)mem_alloc(PAIR(r->ebx, r->ecx), &lin);
        if (!h) { err(r, 0x8013); break; }
        SET16(r->ebx, HI16(lin)); SET16(r->ecx, lin);
        SET16(r->esi, 0); SET16(r->edi, h);
        break;
    }
    case 0x0504: {                  /* DPMI 1.0: allocate linear block, EBX = address or 0 */
        /* EDX bit 0: committed, as DPMI 1.0 has it */
        u32 lin, h = r->ebx == 1 ? 0 : (u32)mem_alloc_at(r->ecx, r->ebx, r->edx & 1, &lin);
        if (!h) { err(r, r->ebx ? 0x8012 : 0x8013); break; }
        r->ebx = lin;
        r->esi = h;
        break;
    }
    case 0x0502:
        v = PAIR(r->esi, r->edi);
        if (!handle_ok(v)) { err(r, 0x8023); break; }
        mem_free((int)v - 1);
        break;
    case 0x0503: {                  /* resize: new block, copy, free old */
        u32 h = PAIR(r->esi, r->edi), lin, size = PAIR(r->ebx, r->ecx);
        if (!handle_ok(h)) { err(r, 0x8023); break; }
        /* the old block's pages count as free for the new one */
        u32 old = H->blocks[h - 1].npages;
        H->dos_pages -= H->dos_quota ? old : 0;
        u32 nh = (u32)mem_alloc(size, &lin);
        H->dos_pages += H->dos_quota ? old : 0;
        if (!nh) { err(r, 0x8013); break; }
        u32 n = H->blocks[h - 1].size < size ? H->blocks[h - 1].size : size;
        memcpy((void *)lin, (void *)H->blocks[h - 1].lin, n);
        mem_free((int)h - 1);
        SET16(r->ebx, HI16(lin)); SET16(r->ecx, lin);
        SET16(r->esi, 0); SET16(r->edi, nh);
        break;
    }
    case 0x0600: {                  /* lock: the pages stay in memory for good */
        u32 lin = PAIR(r->ebx, r->ecx), n = PAIR(r->esi, r->edi);
        if (!DOSHOST && n && lin + n > lin)
            for (u32 a = lin & ~0xFFFu; a < lin + n && a >= (lin & ~0xFFFu); a += 4096)
                mm_lin2phys(a);     /* brought in from the swap file and pinned */
        break;
    }
    case 0x0601: case 0x0602: case 0x0603:
    case 0x0702: case 0x0703:
        break;                      /* a locked page stays pinned (our choice) */
    case 0x0604:
        SET16(r->ebx, 0);
        SET16(r->ecx, 4096);
        break;
    case 0x0800: {                  /* map physical memory */
        u32 phys = PAIR(r->ebx, r->ecx), size = PAIR(r->esi, r->edi);
        u32 off = phys & 0xFFF, npages = (off + size + 4095) / 4096;
        int b = block_new();
        /* a DOS VM's client maps into its own range: the shared arena is
         * the system client's */
        u32 lin = b < 0 || !size ? 0 : DOSHOST ? lin_take(npages) : shared_take(npages);
        if (!lin) { err(r, 0x8021); break; }
        u32 p = 0;
        while (p < npages && mm_map_user(lin + p * 4096, (phys & ~0xFFFu) + p * 4096, 1))
            p++;
        if (p < npages) {           /* no memory for the page tables */
            while (p)
                mm_unmap(lin + --p * 4096);
            err(r, 0x8013);
            break;
        }
        H->blocks[b].lin = lin; H->blocks[b].size = size; H->blocks[b].npages = npages;
        H->blocks[b].used = 1; H->blocks[b].phys_map = 1; H->blocks[b].as = DOSHOST ? (u8)H->cur_as : AS_SHARED;
        H->blocks[b].pinned = 0;
        v = lin + off;
        SET16(r->ebx, HI16(v)); SET16(r->ecx, v);
        break;
    }
    case 0x0801:
        break;
    case 0x0900: case 0x0901: case 0x0902: {
        u32 was = (u32)cur_if(r);
        if (DOSHOST) {
            if (fn != 0x0902)
                vif_set(fn == 0x0901);
        } else {
            if (fn == 0x0900) r->eflags &= ~EFL_IF;
            if (fn == 0x0901) r->eflags |= EFL_IF;
        }
        r->eax = (r->eax & ~0xFFu) | was;
        break;
    }
    case 0x0B00: {                  /* set debug watchpoint at BX:CX, DL bytes, DH type */
        u32 len = r->edx & 0xFF, type = (r->edx >> 8) & 0xFF, i;
        if ((len != 1 && len != 2 && len != 4) || type > 2) { err(r, 0x8021); break; }
        for (i = 0; i < 4 && H->wp_used[i]; i++)
            ;
        if (i == 4) { err(r, 0x8016); break; }
        /* DR7: R/W 00 execute, 01 write, 11 read or write; LEN 00, 01, 11 */
        H->wp_addr[i] = PAIR(r->ebx, r->ecx);
        H->wp_rwlen[i] = (u8)((type == 0 ? 0 : type == 1 ? 1 : 3) | (len == 1 ? 0 : len == 2 ? 1 : 3) << 2);
        if (type == 0)
            H->wp_rwlen[i] = 0;         /* execute: length 1 */
        H->wp_used[i] = 1;
        H->wp_hit &= (u8)~(1u << i);
        SET16(r->ebx, i);
        wp_load();
        break;
    }
    case 0x0B01: case 0x0B02: case 0x0B03: {    /* clear, state, reset watchpoint BX */
        u32 i = r->ebx & 0xFFFF;
        if (i >= 4 || !H->wp_used[i]) { err(r, 0x8023); break; }
        if (fn == 0x0B02) {
            SET16(r->eax, H->wp_hit >> i & 1);
        } else {
            H->wp_hit &= (u8)~(1u << i);
            if (fn == 0x0B01) {
                H->wp_used[i] = 0;
                wp_load();
            }
        }
        break;
    }
    case 0x0E00: {                  /* coprocessor status (DPMI 0.9) */
        /* bit 0: MP for the client, bit 2: a coprocessor is there, bits
         * 4-7 its type (3: 387, 4: 486 and later). A DOS extender asks
         * this before it lets the program use the FPU. */
        u32 fam = boot.has_cpuid ? (boot.cpu_sig >> 8) & 0xF : 4;
        u32 st = vm_fpu_present() ? 0x1 | 0x4 | ((fam >= 4 ? 4u : 3u) << 4) : 0;
        SET16(r->eax, st);
        break;
    }
    case 0x0E01:                    /* set coprocessor emulation: the FPU is used as it is */
        break;
    default:
        err(r, 0x8001);
        break;
    }
}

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
 * setting W98RW_VMDPMIMEM in KiB, or by default (AUTO) as a Windows 98
 * DOS box's "Auto": 16 MiB on a machine with up to 64 MiB, else all of it
 * but 5 MiB. Some programs take blocks until the host refuses and then
 * want free memory left for later (System Shock's "Not enough memory to
 * make email cursor" with no limit). */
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

/* A host for DOS VM v (the running one), mapped; NULL if there is no
 * memory. With a client there already (a DPMI program that started
 * another one, as Fallout's DOS installer starts SOUND.EXE, both under
 * DOS/4GW): the new host is nested, its client gets an LDT and a client
 * range of its own, and the outer client's come back when it ends, as in
 * a Windows 98 DOS box, which takes any number of clients in a VM. */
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


int dpmi_vm_client(struct vm *v)
{
    return v->dh ? v->dh->active : v == dpmi_vm && host0.active;
}

int dpmi_vif(const struct regs *r) { return cur_if(r); }

int dpmi_direct(const struct regs *r) { return !(r->eflags & EFL_VM) && !DOSHOST; }

/* The timer, in a DOS VM's client: a vif off for VIF_LOST_MS is taken as
 * an IF that POPF or IRET meant to set (our choice); the VM would get no
 * interrupt again. */
void dpmi_vif_watch(struct regs *r)
{
    if (!DOSHOST || !H->active || H->vif || (r->eflags & EFL_VM) ||
        vtd_ms_seen() - H->vif_off_ms < VIF_LOST_MS)
        return;
    if (!H->vif_lost)
        kprintf("dpmi: VM %u: interrupts off for %u ms in protected mode (at %x:%p), turned on\n",
                H->vm->id, vtd_ms_seen() - H->vif_off_ms, r->cs, r->eip);
    H->vif_lost = 1;
    H->vif = 1;
}

/* Protected-mode code on the locked stack, for an interrupt or a callback
 * that came while the VM ran real-mode code (r, a V86 frame): r becomes
 * the call of sel:off with an IRET frame that leads to the host stub
 * `stub`, interrupts off. The real-mode registers wait in H->up. 0 if
 * the levels are used up. */
static int up_enter(struct regs *r, u16 sel, u32 off, u32 stub)
{
    if (!H->up_sel || H->nup >= MAX_UP)
        return 0;
    u32 sp = UP_STACK - 16;
    for (int d = H->depth; d-- > 0;)   /* below protected-mode code on it that went down */
        if ((H->ctxs[d].pm.ss | 3) == (H->up_sel | 3)) {
            sp = (H->ctxs[d].pm.esp & 0xFFFF & ~3u) - 0x40;
            break;
        }
    if (sp < 0x400 || sp > UP_STACK)
        return 0;
    H->up_vif[H->nup] = H->vif;
    H->up_mouse[H->nup] = 0;
    H->up[H->nup++] = *r;
    r->eflags = pm_fl(r->eflags & ~(EFL_VM | EFL_TF | 0x4000u)) | 2;
    r->ss = H->up_sel;
    r->esp = sp;
    r->ds = r->es = r->fs = r->gs = 0;
    r->cs = SEL_HOSTCODE;
    r->eip = stub;
    vif_set(1);                     /* the frame: as it was (interrupts on) */
    if (!pm_push_int(r, sel, off))
        return 1;                   /* cannot happen: the stack is the host's */
    vif_set(0);
    return 1;
}

/* the real-mode registers below up level H->nup - 1 again */
static void up_leave(struct regs *r)
{
    H->nup--;
    *r = H->up[H->nup];
    H->vif = H->up_vif[H->nup];
}

/* A hardware interrupt for a DOS VM whose client is down in real mode
 * (INT 21h on its behalf, a BIOS call): with a protected-mode handler of
 * its own, the handler gets it, as under the 9x VMM and DPMI 0.9 have it;
 * the real-mode vector otherwise. */
int dpmi_rm_irq(struct regs *r, u8 vec)
{
    if (!UPCALLS || !H->active || !(r->eflags & EFL_VM) || is_default(vec))
        return 0;
    return up_enter(r, (u16)H->pmvec_sel[vec], H->pmvec_off[vec], STUB_UPRET);
}

/* Real-mode callback stub i (0303h) reached from V86 code. */
static void rmcb_hit(struct regs *r)
{
    u32 i = (u32)((u16)r->eip - rmcb_off0) / 4;
    if (!UPCALLS || !H->active || i >= n_rmcb || !H->rmcb[i].sel) {
        v86_retf(r);                /* nobody's: a far return */
        return;
    }
    if (H->mouse_cb == i + 1) {     /* the mouse driver calls the client's handler */
        struct regs v = *r;
        if (!up_enter(r, H->mouse_sel, H->mouse_off, STUB_CBRET)) {
            v86_retf(r);
            return;
        }
        H->up_mouse[H->nup - 1] = 1;
        r->eax = LO16(v.eax); r->ebx = LO16(v.ebx); r->ecx = LO16(v.ecx);
        r->edx = LO16(v.edx); r->esi = LO16(v.esi); r->edi = LO16(v.edi);
        return;
    }
    uptr s = sel_ptr(H->rmcb[i].rmcs_sel, H->rmcb[i].rmcs_off);
    if (!client_mem(s, 50, 1)) {
        v86_retf(r);
        return;
    }
    poke32(s, r->edi); poke32(s + 4, r->esi); poke32(s + 8, r->ebp); poke32(s + 12, 0);
    poke32(s + 16, r->ebx); poke32(s + 20, r->edx); poke32(s + 24, r->ecx); poke32(s + 28, r->eax);
    poke16(s + 32, (u16)r->eflags);
    poke16(s + 34, (u16)r->v86_es); poke16(s + 36, (u16)r->v86_ds);
    poke16(s + 38, (u16)r->v86_fs); poke16(s + 40, (u16)r->v86_gs);
    poke16(s + 42, (u16)r->eip); poke16(s + 44, (u16)r->cs);
    poke16(s + 46, (u16)r->esp); poke16(s + 48, (u16)r->ss);
    if (!H->rmcb_ss)
        H->rmcb_ss = new_sel(0, 0xFFFF, 0xF2, 0);
    u64 *d = H->rmcb_ss ? sel_desc(H->rmcb_ss) : NULL;
    u16 rss = (u16)r->ss, rsp = (u16)r->esp;
    if (!d || !up_enter(r, H->rmcb[i].sel, H->rmcb[i].off, STUB_CBRET)) {
        v86_retf(r);
        return;
    }
    *d = seg_desc((u32)rss << 4, 0xFFFF, 0xF2, 0);
    r->ds = H->rmcb_ss;
    r->esi = rsp;
    r->es = H->rmcb[i].rmcs_sel;
    r->edi = H->rmcb[i].rmcs_off;
}

/* The callback returned (IRET) with ES:(E)DI at the real-mode registers
 * to go on with. */
static void rmcb_back(struct regs *r)
{
    uptr s = sel_ptr((u16)r->es, rd(r, r->edi));
    up_leave(r);
    if (client_mem(s, 50, 0)) {
        u16 cs, ip;
        rmcs_load(r, s, &cs, &ip);
        r->cs = cs;
        r->eip = ip;
    }
}

static void rmcb_alloc(struct regs *r)
{
    for (u32 i = 0; i < n_rmcb; i++)
        if (!H->rmcb[i].sel) {
            H->rmcb[i].sel = LO16(r->ds) | 3;
            H->rmcb[i].off = rd(r, r->esi);
            H->rmcb[i].rmcs_sel = LO16(r->es) | 3;
            H->rmcb[i].rmcs_off = rd(r, r->edi);
            SET16(r->ecx, rmcb_seg);
            SET16(r->edx, rmcb_off0 + i * 4);
            return;
        }
    err(r, 0x8015);
}

static void rmcb_free(struct regs *r)
{
    u32 i = (u32)(LO16(r->edx) - rmcb_off0) / 4;
    if (LO16(r->ecx) != rmcb_seg || i >= n_rmcb || (LO16(r->edx) - rmcb_off0) % 4 || !H->rmcb[i].sel) {
        err(r, 0x8024);
        return;
    }
    H->rmcb[i].sel = 0;
}

/* A string instruction's element at sel:off (16- or 32-bit addressing) */
static int str_mem(struct regs *r, u16 sel, u32 *off, int asz, int size, int write, uptr *lin)
{
    u32 o = asz ? *off : LO16(*off);
    *lin = sel_ptr(sel, o);
    if (!client_mem(*lin, (u32)size, write)) {
        client_bad_mem(r, *lin, write);
        return 0;
    }
    return 1;
}

/* #GP of a DOS VM's client at IOPL 0: CLI, STI, HLT, and port I/O on a
 * port the VM traps (IN, OUT, INS, OUTS, with REP), done as its V86 code
 * would have them. 0: not one of these, a fault of the client. */
static int dos_gp(struct regs *r)
{
    uptr cb = sel_base((u16)r->cs);
    int big = sel_big((u16)r->cs), osz = big, asz = big, rep = 0;
    u16 seg = (u16)r->ds;
    u32 n = 0;
    u8 op;
    for (;;) {
        uptr a = cb + (big ? r->eip + n : LO16(r->eip + n));
        if (n > 14 || !readable(a, 1))
            return 0;
        op = peek8(a);
        n++;
        if (op == 0x66) osz ^= 1;
        else if (op == 0x67) asz ^= 1;
        else if (op == 0xF3 || op == 0xF2) rep = 1;
        else if (op == 0xF0) ;
        else if (op == 0x26) seg = (u16)r->es;
        else if (op == 0x2E) seg = (u16)r->cs;
        else if (op == 0x36) seg = (u16)r->ss;
        else if (op == 0x3E) seg = (u16)r->ds;
        else if (op == 0x64) seg = (u16)r->fs;
        else if (op == 0x65) seg = (u16)r->gs;
        else break;
    }
    int size = (op & 1) ? (osz ? 4 : 2) : 1, port = -1;
    switch (op) {
    case 0xFA:                      /* CLI */
        vif_set(0);
        break;
    case 0xFB:                      /* STI */
        vif_set(1);
        break;
    case 0xF4:                      /* HLT: idle */
        break;
    case 0xE4: case 0xE5: case 0xE6: case 0xE7: {
        uptr a = cb + (big ? r->eip + n : LO16(r->eip + n));
        if (!readable(a, 1))
            return 0;
        port = peek8(a);
        n++;
        break;
    }
    case 0xEC: case 0xED: case 0xEE: case 0xEF:
    case 0x6C: case 0x6D: case 0x6E: case 0x6F:
        port = LO16(r->edx);
        break;
    default:
        return 0;
    }
    if (port >= 0 && op >= 0xE4) {
        u32 v;
        if (op & 2) {
            if (!v86_port_out((u16)port, size, size == 4 ? r->eax : r->eax & (size == 2 ? 0xFFFF : 0xFF)))
                return 0;
        } else {
            if (!v86_port_in((u16)port, size, &v))
                return 0;
            if (size == 1)
                r->eax = (r->eax & ~0xFFu) | (v & 0xFF);
            else if (size == 2)
                r->eax = (r->eax & ~0xFFFFu) | (v & 0xFFFF);
            else
                r->eax = v;
        }
    } else if (port >= 0) {         /* INS (6Ch/6Dh), OUTS (6Eh/6Fh) */
        u32 cnt = rep ? (asz ? r->ecx : LO16(r->ecx)) : 1, v;
        int step = (r->eflags & 0x400) ? -size : size, out = op >= 0x6E;
        u32 *idx = out ? &r->esi : &r->edi;
        u16 sel = out ? seg : (u16)r->es;
        if (!v86_port_hooked((u16)port))
            return 0;
        while (cnt) {
            uptr lin;
            if (!str_mem(r, sel, idx, asz, size, !out, &lin))
                return 1;
            if (out) {
                v = size == 1 ? peek8(lin) : size == 2 ? peek16(lin) : peek32(lin);
                if (!v86_port_out((u16)port, size, v))
                    return 0;
            } else {
                if (!v86_port_in((u16)port, size, &v))
                    return 0;
                if (size == 1) poke8(lin, (u8)v);
                else if (size == 2) poke16(lin, (u16)v);
                else poke32(lin, v);
            }
            *idx = asz ? *idx + (u32)step : (*idx & 0xFFFF0000u) | LO16(*idx + (u32)step);
            cnt--;
            if (rep)
                r->ecx = asz ? cnt : (r->ecx & 0xFFFF0000u) | cnt;
        }
    }
    r->eip = big ? r->eip + n : (r->eip & 0xFFFF0000u) | LO16(r->eip + n);
    if (op == 0xFB)
        vm_deliver_pending(r);
    else if (op == 0xF4)
        vm_yield(r);
    return 1;
}

/* ----------------------------------------------------- traps from ring 3 */

/* Remembers the frame of the code a hardware interrupt stopped (eip..esp:
 * before the frames were pushed; at: esp with its copy on top). The
 * oldest go when the client never returns from that many. */
static void irqf_save(u32 eip, u32 cs, u32 fl, u32 ss, u32 esp, u32 at)
{
    if (H->nirqf == MAX_IRQF) {
        for (u32 i = 1; i < MAX_IRQF; i++)
            H->irqf[i - 1] = H->irqf[i];
        H->nirqf--;
    }
    H->irqf[H->nirqf].eip = eip;
    H->irqf[H->nirqf].cs = cs;
    H->irqf[H->nirqf].eflags = fl;
    H->irqf[H->nirqf].ss = ss;
    H->irqf[H->nirqf].esp = esp;
    H->irqf[H->nirqf].at = at;
    H->nirqf++;
}

/* A client code selector the interrupted code could have run in. */
static int irq_cs_ok(u32 cs)
{
    return (cs & 3) == 3 && ((cs & 4) || cs == SEL_HOSTCODE ||
                             (sel_host16 && (cs & ~3) == (sel_host16 & ~3)));
}

/* STUB_IRQRET: back to the code the interrupt stopped. That frame is on
 * the client stack, where the handler's IRET leaves esp; a handler that
 * switched stacks and came back on another one (or wrote over the frame)
 * would send the client to a selector it never ran in, so the host's own
 * copy is used then. */
static void irq_return(struct regs *r)
{
    int k = (int)H->nirqf - 1;
    while (k >= 0 && !(H->irqf[k].ss == (r->ss & 0xFFFF) && H->irqf[k].at == r->esp))
        k--;
    if (k >= 0) {
        H->nirqf = (u32)k;          /* frames above it were abandoned */
        u32 eip0 = r->eip;
        pm_pop_iret(r, 1);
        if (r->eip != eip0 && irq_cs_ok(r->cs))
            return;
    } else if (!H->nirqf) {
        pm_pop_iret(r, 1);
        return;
    } else {
        k = (int)--H->nirqf;
    }
    if (!H->irqf_bad) {
        kprintf("dpmi: interrupt handler left a bad frame (%x:%x at %x:%x), back to %x:%x\n",
                r->cs, r->eip, r->ss, r->esp, H->irqf[k].cs, H->irqf[k].eip);
        H->irqf_bad = 1;
    }
    u32 fl = H->irqf[k].eflags;
    r->eip = H->irqf[k].eip;
    r->cs = H->irqf[k].cs;
    r->ss = H->irqf[k].ss;
    r->esp = H->irqf[k].esp;
    vif_set(fl & EFL_IF);
    r->eflags = pm_fl((fl & ~(EFL_VM | 0x4000u)) | 2);
}

int dpmi_irq(struct regs *r, u8 vec)
{
    if (DOSHOST && !is_default(vec)) {
        /* two frames: the interrupted code's, and one that returns to
         * STUB_IRQRET, which takes the first one off with its vif */
        u32 eip = r->eip, cs = r->cs, fl = cur_flags(r), ss = r->ss, esp = r->esp;
        if (pm_push_int(r, SEL_HOSTCODE, STUB_IRQRET)) {
            irqf_save(eip, cs, fl, ss, esp, r->esp);
            vif_set(0);
            pm_push_int(r, H->pmvec_sel[vec], H->pmvec_off[vec]);
        } else if ((r->eflags & EFL_VM) && vec != vpic_vector(1)) {
            v86_reflect(r, vec);
        }
        return 1;
    }
    if (!is_default(vec)) {
        /* a client that ended on its bad stack leaves the interrupt to
         * the real-mode handler (its EOI); the keyboard's was answered
         * in vm.c */
        if (!pm_push_int(r, H->pmvec_sel[vec], H->pmvec_off[vec]) && (r->eflags & EFL_VM) &&
            vec != vpic_vector(1))
            v86_reflect(r, vec);
        return 1;
    }
    if (!reflect_int(r, vec, done_irq))
        panic("dpmi: cannot reflect IRQ");
    return 1;
}

/* mapped memory below the kernel, for the fault report */
static int readable(uptr lin, u32 n) { return mm_mapped_range(lin, n); }

static void client_fault_end(struct regs *r);

/* DPMI 0.9 exception handlers (0202h/0203h). The handler is called with
 * a frame on the client's stack: the return address (the host's
 * STUB_EXCRET, for a far return), the error code, then CS:EIP, EFLAGS and
 * SS:ESP of the fault, dwords for a 32-bit client and words for a 16-bit
 * one. It returns with RETF, and the host resumes at the frame's CS:EIP,
 * EFLAGS and SS:ESP, which it may have changed; or it chains to the
 * handler 0202h gave it (the host's). A DOS extender's handler so passes
 * a divide error on to the program's own INT 0 handler: System Shock's
 * 3D code divides by zero now and then and has one. */
static int dpmi_exc_push(struct regs *r)
{
    u32 n = r->vec;
    if (n >= N_EXC || !H->exc_hsel[n] || (r->eflags & EFL_VM) || (r->cs & 3) != 3)
        return 0;
    u16 ss = (u16)r->ss;
    u32 sp = r->esp;
    if (H->exc_sel && (ss | 3) != (H->exc_sel | 3)) {
        ss = H->exc_sel;            /* the locked stack; a nested fault stays on it */
        sp = UP_STACK - 16;
    }
    uptr base = sel_base(ss);
    int big = sel_big(ss), w = H->cl.bits32 ? 4 : 2;
    if (!big)
        sp = LO16(sp);
    u32 low = sp - 8 * (u32)w;
    if ((!big && (sp < 8u * (u32)w || low > 0x10000 - 8u * (u32)w)) || !client_mem(base + low, 8u * (u32)w, 1))
        return 0;
    u32 f[8] = { STUB_EXCRET, SEL_HOSTCODE, r->err, r->eip, r->cs, cur_flags(r), r->esp, r->ss };
    for (u32 i = 0; i < 8; i++) {
        if (w == 4)
            poke32(base + low + i * 4, f[i]);
        else
            poke16(base + LO16(low + i * 2), (u16)f[i]);
    }
    r->esp = big ? low : (ss == (u16)r->ss ? r->esp & 0xFFFF0000u : 0) | LO16(low);
    r->ss = ss;
    r->cs = H->exc_hsel[n];
    r->eip = H->exc_hoff[n];
    r->eflags &= ~EFL_TF;
    return 1;
}

/* Back from a client's exception handler (at STUB_EXCRET, the return
 * address popped: SS:ESP at the error code), or (host: the handler
 * chained to STUB_EXC + n * 4, SS:ESP at the return address) the host's
 * own handling of exception n: exceptions 0-5 and 7 go on to the
 * client's protected-mode interrupt handler if it set one, as an
 * interrupt at the faulting instruction; anything else ends the client. */
static void dpmi_exc_back(struct regs *r, int host, u32 n)
{
    uptr base = sel_base((u16)r->ss);
    int big = sel_big((u16)r->ss), w = H->cl.bits32 ? 4 : 2;
    u32 sp = (big ? r->esp : LO16(r->esp)) + (host ? 2u * (u32)w : 0);
    if (!client_mem(base + (big ? sp : LO16(sp)), 6u * (u32)w, 0)) {
        client_bad_mem(r, base + sp, 0);
        return;
    }
    u32 f[6];
    for (u32 i = 0; i < 6; i++)
        f[i] = w == 4 ? peek32(base + sp + i * 4) : peek16(base + LO16(sp + i * 2));
    r->err = f[0];
    r->eip = f[1];
    r->cs = f[2] & 0xFFFF;
    u32 fl = w == 4 ? f[3] : (r->eflags & 0xFFFF0000u) | f[3];
    r->esp = w == 4 ? f[4] : (r->esp & 0xFFFF0000u) | f[4];
    r->ss = f[5] & 0xFFFF;
    if ((r->cs & 3) != 3 || (r->ss & 3) != 3) {     /* the handler wrote nonsense */
        r->vec = 13;
        client_fault_end(r);
        return;
    }
    if (DOSHOST)
        vif_set(fl & EFL_IF);
    r->eflags = pm_fl((fl & 0x0CD5u) | 2) & ~(EFL_VM | 0x4000u);
    if (!host)
        return;
    r->vec = n;
    if ((n <= 5 || n == 7) && !is_default(n)) {
        pm_push_int(r, H->pmvec_sel[n], H->pmvec_off[n]);
        return;
    }
    client_fault_end(r);
}

/* A fault of the client that nothing above took: KERNEL32's exception
 * dispatcher gets it (a Win32 program: its process ends, or its handler
 * goes on), else the client's DPMI exception handler; with neither the
 * client ends with the usual report. */
static void client_fault(struct regs *r)
{
    if (exc_deliver(r) || dpmi_exc_push(r))
        return;
    client_fault_end(r);
}

/* No handler of the client's takes the exception: the report, and the
 * client ends. */
static void client_fault_end(struct regs *r)
{
    static const char *const names[] = { "divide error", "debug", "NMI", "breakpoint",
        "overflow", "bound", "invalid opcode", "no FPU", "double fault", "?",
        "invalid TSS", "segment not present", "stack fault", "general protection",
        "page fault" };
    kprintf("dpmi: client %s at %x:%p err %x\n", r->vec < 15 ? names[r->vec] : "exception",
            r->cs, r->eip, r->err);
    dump_regs(r);
    uptr ip = sel_ptr((u16)r->cs, r->eip);
    /* the usual fault report: selectors, the top of the stack and the
     * code bytes at the fault address (docs/CLEANROOM.md, "Fault reports") */
    kprintf("sregs: ds=%x es=%x fs=%x gs=%x ss:esp=%x:%p\n", r->ds, r->es, r->fs, r->gs, r->ss, r->esp);
    {
        u16 ss_[4] = { (u16)r->ds, (u16)r->es, (u16)r->fs, (u16)r->gs };
        for (int i = 0; i < 4; i++) {
            u64 *d = sel_desc(ss_[i]);
            if (d)
                kprintf("  %x: base %x limit %x attr %x\n", ss_[i], desc_base(*d),
                        (u32)((*d & 0xFFFF) | ((*d >> 32) & 0xF0000)), (u32)((*d >> 40) & 0xF0FF));
        }
    }
    uptr sp = sel_ptr((u16)r->ss, r->esp);
    for (u32 i = 0; i < (dpmi_trace ? 64u : 8u) && readable(sp + 2 * i, 16); i += 8)
        kprintf("stack: %x %x %x %x %x %x %x %x\n", peek16(sp + 2 * i), peek16(sp + 2 * i + 2),
                peek16(sp + 2 * i + 4), peek16(sp + 2 * i + 6), peek16(sp + 2 * i + 8),
                peek16(sp + 2 * i + 10), peek16(sp + 2 * i + 12), peek16(sp + 2 * i + 14));
    if (readable(ip, 8))
        kprintf("code: %x %x %x %x %x %x %x %x\n", peek8(ip), peek8(ip + 1), peek8(ip + 2), peek8(ip + 3),
                peek8(ip + 4), peek8(ip + 5), peek8(ip + 6), peek8(ip + 7));
    client_terminate(r, 0xFF);
}

/* The "MS-DOS" extensions' entry (INT 2Fh AX=168Ah): AX=0100h gives in AX
 * a read-only ring-3 selector for the client's LDT, which RTM reads its
 * descriptors through; CF set for anything else. The LDT is the first
 * two pages of the host, opened to ring 3 until the host goes. */
static void msdos_call(struct regs *r)
{
    if (LO16(r->eax) != 0x0100) {
        set_cf(r, 1);
        return;
    }
    if (!H->ldt_ro_sel) {
        H->ldt_ro_sel = new_sel((u32)H->ldt, sizeof H->ldt - 1, 0xF0, 0);
        if (H->ldt_ro_sel && !H->ldt_shared) {
            mm_user_share((u32)H->ldt, sizeof H->ldt);
            H->ldt_shared = 1;
        }
    }
    if (!H->ldt_ro_sel) {
        set_cf(r, 1);
        return;
    }
    SET16(r->eax, H->ldt_ro_sel | 3);
    set_cf(r, 0);
}

/* INT 33h AX=000Ch of a 16-bit DOS client: its handler ES:DX is called
 * from protected mode, with the driver's registers, as under Windows (the
 * driver in real mode gets a callback stub instead; the handler's RETF
 * ends the driver's far call). 1: done or on its way to the driver. */
static void done_mouse(struct regs *r, const struct regs *v, struct ctx *c)
{
    u32 dx = r->edx;
    done_int(r, v, c);
    r->edx = dx;
    if (H->xl.stub)
        pm_pop_iret(r, 0);
}

static int mouse_call(struct regs *r, int stub)
{
    if (!DOSHOST || H->cl.bits32 || LO16(r->eax) != 0x000C)
        return 0;
    int set = LO16(r->ecx) && (LO16(r->es) & ~3);
    if (set && !H->mouse_cb)
        for (u32 i = 0; i < n_rmcb; i++)
            if (!H->rmcb[i].sel) {
                H->rmcb[i].sel = 0xFFFF;    /* taken: the mouse handler's */
                H->mouse_cb = (u8)(i + 1);
                break;
            }
    if (set && !H->mouse_cb)
        return 0;
    if (set) {
        H->mouse_sel = LO16(r->es) | 3;
        H->mouse_off = LO16(r->edx);
    }
    H->xl.stub = (u8)stub;
    if (!reflect_int(r, 0x33, done_mouse)) {
        client_terminate(r, 0xFF);
        return 1;
    }
    r->v86_es = set ? rmcb_seg : 0;
    SET16(r->edx, set ? rmcb_off0 + (H->mouse_cb - 1) * 4 : 0);
    return 1;
}

/* The vendor API by function number (EAX): which part of the kernel has
 * it. Inline in both places dpmi_trap finds the call: every call of
 * KERNEL32 into the kernel comes through here. */
static inline __attribute__((always_inline)) void vendor_dispatch(struct regs *r)
{
    if (r->eax >= 0x300 && r->eax < 0x400)
        as_vendor_call(r);
    else if (r->eax >= 0x400 && r->eax < 0x420)
        kdrv_vendor_call(r);
    else if (r->eax >= 0x420 && r->eax < 0x430)
        kfs_vendor_call(r);
    else if (r->eax >= 0x430 && r->eax < 0x440)
        ntk_vendor_call(r);
    else if (r->eax >= 0x440 && r->eax < 0x44A)
        dioc_vendor_call(r);
    else if (r->eax >= 0x450 && r->eax < 0x456)
        usb_vendor_call(r);
    else if (r->eax == 0x456)
        klog_vendor_call(r);
    else if (r->eax >= 0x458 && r->eax < 0x45E)
        com_vendor_call(r);
    else if (r->eax >= 0x460 && r->eax < 0x464)
        apm_vendor_call(r);
    else if (r->eax >= 0x464 && r->eax < 0x468)
        gart_vendor_call(r, (int)H->cur_as);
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

int dpmi_trap(struct regs *r)
{
    if (!H->active)
        return 0;
    if (r->vec == 13 && (r->err & 2) && r->eip == STUB_VENDOR &&
        (r->cs & ~3) == (SEL_HOSTCODE & ~3)) {
        r->eip += 2;                /* the vendor API, KERNEL32's way in: first */
        vendor_call(r);
        return 1;
    }
    if (r->vec == 13 && (r->err & 2) && r->eip == STUB_MSDOS &&
        ((r->cs & ~3) == (SEL_HOSTCODE & ~3) || (sel_host16 && (r->cs & ~3) == (sel_host16 & ~3)))) {
        r->eip += 2;                /* on to the RETF */
        msdos_call(r);
        return 1;
    }
    if (r->vec == 13 && (r->err & 2)) { /* INT n hit a DPL-0 gate */
        u8 vec = (u8)(r->err >> 3);
        if (sel_host16 && (r->cs & ~3) == (sel_host16 & ~3) && r->eip == STUB_NEST) {
            vmm_nest_pm_return(r);  /* returns only when there was no nesting */
            return 0;
        }
        if (sel_host16 && (r->cs & ~3) == (sel_host16 & ~3) && r->eip >= STUB_PMAPI &&
            r->eip < STUB_PMAPI + MAX_PMAPI * 4 && !(r->eip & 3)) {
            u32 cs = r->cs, eip = r->eip;
            vmm_pm_api(r, (r->eip - STUB_PMAPI) / 4);
            if (r->cs == cs && r->eip == eip)
                r->eip += 2;            /* on to the 16-bit RETF */
            return 1;
        }
        if ((r->cs & ~3) == (SEL_HOSTCODE & ~3) &&
            (r->eip == STUB_EXCRET || (r->eip >= STUB_EXC && r->eip < STUB_EXC + N_EXC * 4 && !(r->eip & 3)))) {
            dpmi_exc_back(r, r->eip != STUB_EXCRET, (r->eip - STUB_EXC) / 4);
            if (DOSHOST)
                vm_deliver_pending(r);
            return 1;
        }
        if ((r->cs & ~3) == (SEL_HOSTCODE & ~3) && UPCALLS &&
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
        if ((r->cs & ~3) == (SEL_HOSTCODE & ~3)) {
            if (r->eip >= STUB_PMCB && r->eip < STUB_PMCB + MAX_PMCB * 4 && !(r->eip & 3)) {
                u32 cs = r->cs, eip = r->eip;
                vmm_pm_callback(r, (r->eip - STUB_PMCB) / 4);
                if (r->cs == cs && r->eip == eip)
                    r->eip += 2;        /* on to the RETF */
                return 1;
            }
            if (r->eip == STUB_VENDOR) {
                r->eip += 2;            /* on to the RETF (before a thread switch) */
                vendor_call(r);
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
                u32 fn = LO16(r->eax);
                /* a call that waits for DOS waits here, at the stub (int31
                 * would rewind to an INT 31h that is not there) */
                if (fn >= 0x0100 && fn <= 0x0102 &&
                    vm_dos_gate(r, fn == 0x0100 ? 0x48 : fn == 0x0101 ? 0x49 : 0x4A, 0))
                    return 1;
                if (fn == 0x0300 && (u8)r->ebx == 0x21 && vm_count > 1 &&
                    vm_dos_gate(r, peek8(sel_ptr((u16)r->es, rd(r, r->edi)) + 29), 0))
                    return 1;
                pm_pop_iret(r, 0);
                int31(r);
                return 1;
            }
            if (n == 0x21 && vm_dos_gate(r, (u8)(r->eax >> 8), 0))
                return 1;
            if ((n == 0x21 && xl_call(r, 1)) || (n == 0x33 && mouse_call(r, 1)))
                return 1;
            if (n == 0x21 ? !reflect21(r, psp_call(r) ? done_stub_psp : done_stub) : !reflect_int(r, (u8)n, done_stub))
                client_terminate(r, 0xFF);
            return 1;
        }
        if (vec == 0x21 && is_default(0x21) && vm_dos_gate(r, (u8)(r->eax >> 8), 0))
            return 1;
        /* INT n is two bytes; only INT3 (CCh) and INTO (CEh) are one */
        r->eip += (vec == 3 || vec == 4) && peek8(sel_ptr((u16)r->cs, r->eip)) != 0xCD ? 1 : 2;
        /* INT 3 in a Win32 program's 32-bit code that hooked no vector 3
         * of its own: the breakpoint exception, as Windows 98 raises it,
         * EIP past the instruction (KERNEL32's dispatcher, a debugger) */
        if (vec == 3 && is_default(3) && H->exc_eip && sel_big((u16)r->cs) && exc_push(r, 3))
            return 1;
        if (dpmi_trace && vec != 0x31)
            kprintf("dpmi: INT %x ax=%x bx=%x cx=%x dx=%x es:di=%x:%x\n", vec, LO16(r->eax), LO16(r->ebx), LO16(r->ecx), LO16(r->edx), LO16(r->es), LO16(r->edi));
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
            int i = vmm_pm_api_slot(LO16(r->ebx));
            if (dpmi_trace)
                kprintf("dpmi: PM API entry of VxD %x: %s\n", LO16(r->ebx), i >= 0 ? "yes" : "none");
            r->es = i >= 0 && sel_host16 ? sel_host16 : 0;
            SET16(r->edi, i >= 0 && sel_host16 ? STUB_PMAPI + (u32)i * 4 : 0);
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
        if (!is_default(vec)) {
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
            r->ebx = sel_big((u16)r->cs) ? H->pmvec_off[r->eax & 0xFF] : (r->ebx & 0xFFFF0000u) | LO16(H->pmvec_off[r->eax & 0xFF]);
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
    if (r->vec == 13 && peek8(sel_ptr((u16)r->cs, r->eip)) == 0xF4) {
        r->eip++;                   /* HLT: idle */
        vm_yield(r);
        return 1;
    }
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
    client_fault(r);
    /* a hardware interrupt that was on its way to the client's handler
     * still has to be answered (its EOI): by the real-mode handler, now
     * that the client has ended. The keyboard's was answered in vm.c. */
    if (vec >= IRQ_BASE && vec < IRQ_BASE + 16 && vec != IRQ_BASE + 1 && (r->eflags & EFL_VM))
        v86_reflect(r, vpic_vector(vec - IRQ_BASE));
}

/* --------------------------------------------- entering protected mode */

static void enter_pm(struct regs *r)
{
    /* A DOS VM's program gets a host of its own, and so does a program
     * that a client started while it waits in real mode (host_new). In
     * the system VM a program KERNEL32 started gets the machine
     * (dosrun_out), others are refused. */
    if (vm_cur->id != 1 && (!vm_cur->dh || (vm_cur->dh == H && H->active && H->depth)) && !host_new(vm_cur)) {
        kprintf("dpmi: no memory for VM %u's host\n", vm_cur->id);
        set_cf(r, 1);
        v86_retf(r);
        return;
    }
    if (H->active && (DOSHOST || !dosrun_out(r))) {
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

    for (u32 v = 0; v < 256; v++) {
        H->pmvec_sel[v] = vxd_sel[v] ? vxd_sel[v] : SEL_HOSTCODE;
        H->pmvec_off[v] = vxd_sel[v] ? vxd_off[v] : v * 4;
    }
    u16 cs = new_sel((u32)H->cl.rm_cs << 4, 0xFFFF, 0xFA, 0);
    H->cl.cs0 = cs;
    u16 ds = new_sel((u32)r->v86_ds << 4, 0xFFFF, 0xF2, 0);
    u16 ss = r->ss == r->v86_ds ? ds : new_sel((u32)r->ss << 4, 0xFFFF, 0xF2, 0);
    u16 es = new_sel((u32)H->cl.psp << 4, 0xFF, 0xF2, 0);
    H->cl.env_sel = H->cl.env_seg ? new_sel((u32)H->cl.env_seg << 4, 0xFFFF, 0xF2, 0) : 0;
    if (H->cl.env_sel)
        poke16(((uptr)H->cl.psp << 4) + 0x2C, H->cl.env_sel);
    H->active = 1;
    if (!DOSHOST)
        dpmi_vm = vm_cur;
    ct_reset();                     /* the client is thread 0, and it runs */
    H->exc_eip = 0;
    if (UPCALLS) {
        /* the locked stack for interrupts and callbacks from real mode */
        u32 lin;
        H->vif = (r->eflags & EFL_IF) != 0;
        H->nup = H->nirqf = 0;
        if (mem_alloc(UP_STACK, &lin))
            H->up_sel = new_sel(lin, UP_STACK - 1, 0xF2, H->cl.bits32 ? 0x4 : 0);
        /* and for a 16-bit client's exception handlers (DPMI 0.9: they run
         * on a locked stack of the host's). Borland's RTM writes below
         * the faulting SS:SP from its handler (a far call to its segment
         * loader); on the client's own stack that overwrote the frame. */
        if (!H->cl.bits32 && mem_alloc(UP_STACK, &lin))
            H->exc_sel = new_sel(lin, UP_STACK - 1, 0xF2, 0);
    }
    kprintf("dpmi: %u-bit client, PSP %x, VM %u, entering protected mode\n",
            H->cl.bits32 ? 32 : 16, H->cl.psp, vm_cur->id);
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
static void raw_to_pm(struct regs *r)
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
u16 dpmi_nest_stack(u32 *top)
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
        H->nest_sel = new_sel(nest_lin, NEST_STACK - 1, 0xF2, 0);
    *top = NEST_STACK - 16;
    return H->nest_sel;
}

/* where the nested code's far return goes: the STUB_NEST stub, 16-bit */
u16 dpmi_nest_ret(u32 *off)
{
    *off = STUB_NEST;
    return sel_host16;
}

void dpmi_init(void)
{
    if (!host_reset(&host0))
        panic("dpmi: no memory for the host's tables");
    if (boot.testmode) {
        u32 lin;
        int h = mem_alloc_at(3 * 4096, SHARED_DYN_BASE + 0x400000 - 4096, 1, &lin);
        if (!h || !dpmi_video_selftest(lin))
            panic("dpmi: display page selftest failed");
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
    gdt_set(SEL_LDT >> 3, seg_desc((u32)H->ldt, sizeof H->ldt - 1, 0x82, 0));
    __asm__ volatile("lldt %w0" :: "r"(SEL_LDT));
    v86_callback_alloc(enter_pm, &enter_seg, &enter_off);
    v86_callback_alloc(rm_return, &ret_seg, &ret_off);
    v86_callback_alloc(raw_to_pm, &raw_seg, &raw_off);
    if (!v86_int_stub(0x10, rm_return, &i10_seg, &i10_off))
        i10_seg = 0;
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
 * Code of the system DLLs (in the shared arena) and 16-bit code (Win16
 * programs, __0040H) may still read the BIOS data, as on Windows 98:
 * their fault opens the page for one instruction (the trap flag), and
 * the single-step trap closes it again. */
static u8 null_shut;                /* the entry has no user bit now */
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
    if (!pte || !(*pte & 1)) {
        null_shut = 0;
        return;
    }
    u32 v = shut ? *pte & ~4u : *pte | 4u;
    if (v != *pte) {
        *pte = v;
        invlpg(0);
    }
    null_shut = (u8)shut;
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
    if (r->eip < SHARED_LIN_BASE && sel_big((u16)r->cs))
        return 0;                   /* the program's own 32-bit code: Windows 98's fault */
    /* a system DLL writing the interrupt vectors: a null pointer the
     * program passed in (a structure filled at address 0); Windows 98
     * faults there too, and VM 1 would run the garbage */
    if ((r->err & 2) && cr2 < 0x400 && sel_big((u16)r->cs))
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
int dpmi_null_step(struct regs *r)
{
    if (!null_step || null_step_ct != H->ct_cur || !null_guarded(r))
        return 0;
    null_step = 0;
    if (!null_step_tf)
        r->eflags &= ~EFL_TF;
    null_set(1);
    return !null_step_tf;           /* the program's own single step goes on to it */
}
