/* SPDX-License-Identifier: GPL-2.0-or-later
 * The DPMI host's own declarations, shared by its files: dpmi.c (the host),
 * dpmi21.c (INT 21h translation for 16-bit clients), dosrun.c (handing the
 * machine to a DOS program), p6emu.c (Pentium Pro instructions for
 * older CPUs) and dpmivideo.c (display buffers). The rest of the kernel
 * uses kernel.h. */
#ifndef DPMI_H
#define DPMI_H
#include "kernel.h"

#define LDT_MAX 8192u               /* all a selector can name */
#define LDT_SPECIFIC 16             /* the first ones are kept for INT 31h AX=000Dh */
#define HOST_STUB_LIN 0x003FF000u   /* one ring-3 page of host stubs */
#define STUB_RETF 0x400             /* RETF used by save/restore state */
#define STUB_RAW 0x500              /* raw switch protected -> real mode */
#define STUB_PMCB 0x600             /* VxD PM callbacks: INT 30h ; RETF */
#define STUB_PMAPI 0x740            /* VxD PM API entries, 16-bit: INT 30h ; RETF */
#define MAX_PMAPI 8
#define STUB_IRQ16 0x760            /* end of a 16-bit hardware interrupt handler run on the IRQ stack: INT 30h */
#define STUB_NEST 0x7E0             /* end of a VxD's nested execution: INT 30h */
#define STUB_CBRET 0x7E4            /* end of a real-mode callback (0303h): INT 30h */
#define STUB_UPRET 0x7E8            /* end of an interrupt taken from real mode */
#define STUB_IRQRET 0x7EC           /* end of an interrupt taken in protected mode */
#define STUB_VENDOR 0x7F0           /* vendor API (registry): INT 30h ; RETF */
#define STUB_MSDOS 0x7F4            /* the "MS-DOS" extensions (LDT selector): INT 30h ; RETF */
#define STUB_EXCRET 0x7F8           /* a client's exception handler returns here (RETF): INT 30h */
#define STUB_EXC 0x800              /* the host's own exception handlers, 4 bytes each: INT 30h */
#define N_EXC 32
#define MAX_PMCB 64
#define CLIENT_LIN_BASE 0x00400000u
#define CLIENT_LIN_END 0xB0000000u
#define PRIV_PARAS 0x200            /* host data in the client's DOS memory: the
                                     * INT 21h translation buffer (XB bytes at
                                     * offset 0), then the real-mode stacks */
#define MAX_DEPTH 15
/* The tables of memory blocks, address spaces and threads grow on demand
 * up to these (host_grow): a block's address space is a byte (AS_SHARED
 * 0FFh is none), KERNEL32 has at most 1024 threads, and a block is one
 * VirtualAlloc region, heap, stack or image. */
#define MAX_BLOCKS 16384

/* Blocks at a fixed address (INT 31h/0504h): the client range, or the
 * 9x shared arena below the kernel (where KERNEL32 lives in Windows 98). */
#define SHARED_LIN_BASE 0xB8000000u
#define SHARED_LIN_END 0xC0000000u
/* Shared memory handed out by address: physical maps (a frame buffer must
 * be seen by every process) and the vendor API's shared blocks. Between
 * the client range and this arena are the VxDs' High_Linear views of the
 * VMs (vmm.c). The system DLLs sit at the top, from 0xBE000000. */
#define SHARED_DYN_BASE SHARED_LIN_BASE
#define SHARED_DYN_END 0xBE000000u

/* The host's state of one client. host0 is the system client's (W32RUN
 * with the desktop, or any DPMI program in VM 1); a DOS VM whose program
 * enters protected mode gets one of its own (vm->dh), made then and freed
 * when the program ends: no memory while no DOS program uses DPMI. H is
 * the state of the running VM's client (dpmi_vm_switch). */
#define MAX_AS 255
#define MAX_CT 1024
#define CT_PRIO_NORMAL 8
#define MAX_UP 8
#define MAX_IRQF 32                 /* nested hardware interrupts of a DOS VM's client */
#define MAX_RMCB 32                 /* 0303h: 16 for each of two nested clients */
#define MAX_NEST 15                 /* clients of one size inside another in one host */
struct ctx;
typedef void (*done_fn)(struct regs *r, const struct regs *v, struct ctx *c);
struct ctx {
    struct regs pm;
    done_fn done;
    uptr rmcs;          /* real-mode call structure (0300h-0302h) */
    u32 arg;
};
struct ct {
    u8 state, fpu_valid;
    u8 wake_input;                  /* CT_WAIT: a hardware interrupt wakes it */
    u8 wake_keys;                   /* it waits to look at the kernel's input queue (318h ECX bit 6), 2: with the active window (bit 7) */
    u8 wake_event;                  /* CT_WAIT: each event of that queue wakes it (318h ECX bit 8) */
    u8 woke;                        /* 0: woken by a thread, 2: by time or an interrupt */
    u8 wake_cad;                    /* CT_WAIT: Ctrl+Alt+Del wakes it (318h ECX bit 2) */
    u32 cad_seen;                   /* then: sched_hint.cad when it began to wait */
    u8 wake_power;                  /* CT_WAIT: an APM event wakes it (318h ECX bit 3) */
    u32 power_seen;                 /* then: sched_hint.power when it began to wait */
    u8 wake_msgsrv;                 /* CT_WAIT: work for the message server wakes it (318h ECX bit 4) */
    u32 msgsrv_seen;                /* then: sched_hint.msgsrv when it began to wait */
    u8 wake_dosstd;                 /* CT_WAIT: work for a DOS program's process wakes it (318h ECX bit 9) */
    u32 dosstd_seen;                /* then: sched_hint.dosstd when it began to wait */
    u8 wake_rare;                   /* one of these four */
    union {
        struct {
            u32 wake_ms;            /* CT_WAIT: vtd_ms() when it wakes, or NO_DUE */
            u32 wake_irqs;          /* irq_events when it began to wait */
        };
        struct {
            u32 vq_next;            /* CT_VXD lab: index survives a move of cts */
            struct waiter *vq_call; /* continuation in this waiter's stack allocation */
        };
    };
    u16 fs;                         /* its TEB, for the exception dispatcher */
    u8 prio;                        /* 1-31, CT_PRIO_NORMAL by default */
    u32 held;                       /* another thread took the CPU before its quantum ended (ct_early): H->nheld then, else 0 */
    u8 used;                        /* ms of its next quantum that are gone: used before that, or run too long */
    u8 fresh;                       /* its wait ended and it has not run since */
    u8 ask;                         /* the same, by a signal of a thread or by its time: it need not wait for a quantum's end */
    u32 let_ms;                     /* when it was last let in before one by a signal (ct_early) */
    u32 wake_no;                    /* signalled: how many were before it (H->nsignals), 0: its time came */
    u32 io_gen;                     /* CT_IOWAIT: kio_gen when it began to wait for the disk */
    u32 cpu_ms;                     /* all it has run so far; only differences count */
    u32 ahead_ms;                   /* what it has run, less its share of the time since (ct_ahead) */
    u32 ahead_at;                   /* vtd_ms_seen() up to which that share is counted */
    u32 ran_ms;                     /* vtd_ms_seen() when it last got the CPU */
    u32 low;                        /* it runs although one of a higher priority is ready (ct_low_turn): ms to wait for each ms, else 0 */
    u32 low_rest;                   /* low of such a turn that another thread interrupted: it may go on (ct_low_goes_on), else 0 */
    u32 low_due;                    /* no such turn again before this, by vtd_ms_seen() */
    u32 as;
    struct regs regs;
    u8 fpu[FPU_IMG] __attribute__((aligned(16)));
};
struct blk { u32 lin, size, npages; u8 used, phys_map, as, pinned; };   /* used: its owner (dpmi.c, LDT_CLIENT) */
struct ast { u8 used; u32 lin_next; u32 *pdes; u16 i21_sel; u32 i21_off; };
/* One client: where its program entered protected mode, and as what */
struct dpmi_client {
    u16 psp, env_seg, env_sel, privseg;
    u16 rm_cs, rm_ip, rm_ss, rm_sp;
    int bits32;
    u16 cs0;                        /* the code selector it entered with */
};
/* INT 21h translation for a 16-bit client (xl_call): the call in progress */
struct dpmi_xl { u8 op, stub, fcb; u32 total, done, chunk; };
struct dpmi_outer;                  /* hosts.inc: a client that waits while one it started runs */
struct dpmi_host {
    /* Its LDT: descriptors in kernel address space of their own, who has
     * each (kernel heap), how many there are now (ldt.inc: whole pages, up
     * to LDT_MAX). From the LDT_SPECIFICth on, none is free below ldt_low. */
    u64 *ldt;
    u8 *ldt_used;
    u32 ldt_n, ldt_low;
    /* debug watchpoints (INT 31h AX=0B00h-0B03h): linear address, DR7's
     * R/W and LEN bits, in use, triggered (bits 0-3) */
    u32 wp_addr[4];
    u8 wp_rwlen[4], wp_used[4], wp_hit;
    u16 seg_cache_seg[32], seg_cache_sel[32];
    u32 nseg_cache;
    u32 pmvec_sel[256], pmvec_off[256];
    u16 rmvec_orig[256][2];
    u8 rmvec_saved[256];
    struct dpmi_client cl;          /* the innermost client */
    struct dpmi_outer *waiting;     /* the client that started it, NULL for the first one */
    u8 nest;                        /* clients waiting */
    u8 own;                         /* whose an LDT descriptor or memory block made now is */
    /* phys_map: pages of someone else's memory (a frame buffer); pinned: the
     * block's own frames, which must stay where they are (a bus master's
     * buffer, kdrv.c) */
    struct blk *blocks;             /* kernel heap, blocks_cap of them (host_grow) */
    int blocks_top;                 /* no block in use from here on */
    u32 blocks_cap;
    /* Address spaces (the processes of a Win32 client, made by KERNEL32
     * through the vendor API): each has its own page tables for the client
     * range CLIENT_LIN_BASE..CLIENT_LIN_END; memory above it is shared by
     * all. i21_sel:i21_off: where INT 21h from 16-bit code of the address
     * space goes (31Eh), 0 none */
    struct ast *as_tab;             /* kernel heap, as_cap of them; 0 is always there */
    u32 as_cap;
    u32 cur_as, shared_next;
    struct ctx ctxs[MAX_DEPTH];
    int depth;
    struct ct *cts;                 /* kernel heap, ct_cap of them; 0 is always there */
    u32 ct_cap;
    u32 ct_cur;
    u32 ct_top;                     /* threads above this one are all free */
    u8 ct_idle;                     /* the running thread waits as nobody else can run (318h gave 1) */
    u32 nheld;                      /* threads interrupted before the end of their quantum so far (ct_preempt) */
    u32 nsignals;                   /* threads woken by a signal so far (ct_signal) */
    u32 low_ms;                     /* when one of a lower priority last had its turn (ct_low_turn) */
    u32 ct_since;                   /* vtd_ms() when the running thread's quantum began */
    u32 ct_from;                    /* vtd_ms() of the last switch, handed over or not */
    u32 front;                      /* 1 + the address space of the process with the active window (32Eh), 0 none */
    u32 vcalls;                     /* vendor calls 300h-31Fh so far (the watchdog) */
    u32 exc_eip;                    /* KERNEL32's exception dispatcher (316h) */
    u16 exc_cs, exc_ds;             /* and its selectors */
    u32 exc_spare;                  /* top of its stack for a thread whose own is unusable */
    int exc_spare_ct;               /* the thread on it now */
    u32 open_lin, open_len;         /* KERNEL32's code that may be preempted (325h) */
    u16 nest_sel;
    /* 16-bit hardware interrupt handlers of the system client (Win16
     * drivers) interrupting 32-bit or V86 code: run on a 16-bit stack of
     * their own (own) with a 16-bit frame; the interrupted state is kept
     * here, all the registers of V86 code in irq16_rm */
    u16 irq16_sel;
    u32 ni16;
    struct irq16_frame { u32 eip, cs, eflags, ss, esp, irq; u8 own, v86; } i16[8];
    struct regs irq16_rm;
    u16 ldt_sel;                    /* the "MS-DOS" extensions' LDT selector, 0 none yet */
    u8 ldt_shared;                  /* the LDT's pages are open to ring 3 (until the host goes) */
    int active;                     /* a client runs */
    /* a DOS VM's own host (not host0) */
    struct vm *vm;
    struct dpmi_host *outer;        /* the host of the client that started this one's program, a
                                     * client of the other size (host_new), or NULL */
    u32 *pdes;                      /* its client range, out of the directory while another VM runs */
    u8 vif;                         /* the client's virtual interrupt flag */
    u32 vif_off_ms;                 /* when it was cleared (vtd_ms) */
    u32 if_steps;                   /* > 0: single steps left to the POPF that sets vif again (if_step) */
    u16 up_sel;                     /* the locked stack for interrupts and callbacks from real mode */
    u16 exc_sel;                    /* the locked stack for exception handlers: a 16-bit or a DOS VM's client */
    /* a 16-bit client's DTA (1Ah, sel 0: DOS's own) and its INT 21h call */
    u16 dta_sel;
    u32 dta_off;
    struct dpmi_xl xl;
    u32 up_lin, up_sp;
    u32 nup;                        /* real-mode contexts interrupted (up) */
    struct regs up[MAX_UP];
    u8 up_vif[MAX_UP];              /* vif of the protected-mode code below each */
    u8 up_mouse[MAX_UP];            /* the level is a mouse handler's (mouse_call) */
    u8 mouse_cb;                    /* 1 + the callback stub of a 16-bit client's
                                     * INT 33h handler, 0 none */
    u16 mouse_sel;
    u32 mouse_off;
    u8 vif_lost;                    /* the watchdog turned vif on once (logged) */
    u16 rmcb_ss;                    /* DS of a real-mode callback: the real-mode stack */
    struct { u16 sel, rmcs_sel; u32 off, rmcs_off; } rmcb[MAX_RMCB];  /* 0303h */
    /* a DOS VM's client: pages of its memory blocks, and how many it may
     * have (W98RW_VMDPMIMEM, the "DPMI memory" of a Windows 98 DOS box);
     * 0 for the system client, which has no such limit */
    u32 dos_pages, dos_quota;
    /* exception handlers the client set with 0203h; sel 0: the host's */
    u16 exc_hsel[N_EXC];
    u32 exc_hoff[N_EXC];
    /* hardware interrupts taken by a DOS VM's client: the interrupted
     * code's frame, also kept here, and where its copy on the client stack
     * is (STUB_IRQRET checks it against the one it pops) */
    struct irq_frame { u32 eip, cs, eflags, ss, esp, at; } irqf[MAX_IRQF];
    u32 nirqf;
    u8 irqf_bad;                    /* a bad frame was replaced (logged once) */
};
extern struct dpmi_host host0;      /* in .bss: host_reset at dpmi_init */
extern struct dpmi_host *H;
#define DOSHOST (H != &host0)       /* the running client is a DOS VM's */

/* A DOS VM's client runs with IOPL 0, as under the 9x VMM: its port I/O
 * goes through the I/O permission bitmap like its V86 code's (the VM's
 * virtual PIC, timer, keyboard and VGA), and CLI/STI fault and change a
 * virtual interrupt flag (vif) instead of the real one, which stays set.
 * POPF and IRET cannot change IF at IOPL 0 (DPMI 0.9, "Interrupt Flag
 * Management": a client uses CLI/STI or 0900h-0902h). The system client
 * keeps IOPL 3 and the real flag. */
static inline u32 pm_fl(u32 f)
{
    if (!DOSHOST)
        return f | EFL_IOPL3;
    return (f & ~EFL_IOPL3) | EFL_IF;
}

/* the client's interrupt flag as it sees it: the real one in V86 mode and
 * for the system client, else vif */
static inline int cur_if(const struct regs *r)
{
    if (DOSHOST && !(r->eflags & EFL_VM))
        return H->vif;
    return (r->eflags & EFL_IF) != 0;
}

/* r's flags with IF as the client sees it */
static inline u32 cur_flags(const struct regs *r)
{
    return (r->eflags & ~EFL_IF) | (cur_if(r) ? EFL_IF : 0);
}

static inline void vif_set(int on)
{
    if (H->vif && !on)
        H->vif_off_ms = vtd_ms_seen();
    H->vif = (u8)(on != 0);
}

/* The client leaves its way to a POPF (if_step in callbacks.inc) for the
 * kernel or a handler: no single steps there. */
static inline void if_steps_end(struct regs *r)
{
    if (H->if_steps) {
        H->if_steps = 0;
        r->eflags &= ~EFL_TF;
    }
}

#define LDT_SEL(i) ((u16)(((i) << 3) | 7))
#define LDT_IDX(s) ((u32)(s) >> 3)

/* Address spaces (the processes of a Win32 client, made by KERNEL32 through
 * the vendor API): each has its own page tables for the client range
 * CLIENT_LIN_BASE..CLIENT_LIN_END; memory above it is shared by all. */
#define AS_SHARED 0xFF
#define AS_PDE_FIRST (CLIENT_LIN_BASE >> 22)
#define AS_PDE_N ((CLIENT_LIN_END >> 22) - AS_PDE_FIRST)
/* i21_sel:i21_off: where INT 21h from 16-bit code of the address space
 * goes (31Eh), 0 none */
#define LIN_NEXT (H->as_tab[H->cur_as].lin_next)

#define LO16(v) ((u32)(v) & 0xFFFF)
/* the flags a real-mode interrupt handler returns to its caller */
#define FLAG_MASK (EFL_CF | 0x4 | 0x10 | 0x40 | 0x80 | 0x400 | EFL_OF)
static inline u32 desc_base(u64 d) { return (u32)((d >> 16) & 0xFFFFFF) | (u32)((d >> 56) << 24); }

/* dpmi.c */
extern int dpmi_trace;
void set_cf(struct regs *r, int on);
u64 *sel_desc(u16 sel);                 /* the LDT descriptor of a selector, NULL if it has none */
u16 seg_sel(u16 seg);                   /* a selector for a real-mode segment (0002h) */
uptr sel_ptr(u16 sel, u32 off);         /* the linear address of sel:off */
u16 client_psp(void);
int client_mem(uptr lin, u32 n, int write); /* n bytes of the client's own memory, there (and writable) */
int to_rm(struct regs *r, done_fn done, u16 cs, u16 ip, int iret);
int reflect_int(struct regs *r, u8 vec, done_fn done);  /* INT vec in real mode, then done */
void pm_pop_iret(struct regs *r, int hw);
void client_terminate(struct regs *r, u8 code);
void ct_reset(void);
void ldt_load(void);                    /* the running host's LDT into the CPU */
void host_tabs_free(struct dpmi_host *h);
int host_tabs_dup(struct dpmi_host *h);

/* dpmi21.c: INT 21h of a 16-bit client, translated; 0: not one of ours */
int xl_call(struct regs *r, int stub);

/* dpmivideo.c */
int dpmi_video_locked(u32 lin);
void dpmi_video_forget(u32 lin, u32 n);
void dpmi_video_reset(void);
int dpmi_video_selftest(u32 lin);

/* dosrun.c */
struct dsave;
extern struct dsave *dr_save;           /* the desktop's state while a DOS program has the machine */
static inline int handed_over(void) { return dr_save != NULL; }
int dosrun_out(struct regs *r);
void dosrun_back(void);
void dosrun_vendor(struct regs *r);

/* p6emu.c */
int p6_emulation(void);
int emulate_cmov(struct regs *r);
#endif
