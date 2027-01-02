/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef KERNEL_H
#define KERNEL_H
#include "types.h"
#include "settings.h"
#include "../common/init.h"
#include <stdarg.h>

/* regapi.c: registry hives and the registry for Win32 programs */
struct regs;
void registry_boot(void);
u32 boot_path(char *path, u32 cap);         /* W98RW.SYS's path; the length of its directory part */
void registry_hives(void);
void registry_hives_early(void);   /* the settings, before the kernel's drivers */
const char *registry_setting(const char *name, char *buf, u32 cap);
void registry_vendor_call(struct regs *r);
void vmm_pm_app(int begin, int bits32);     /* Begin_PM_App / End_PM_App to the VxDs (vmm.c) */
void registry_client_gone(void);

/* lib.c */
void *memset(void *d, int c, u32 n);
void *memcpy(void *d, const void *s, u32 n);
int mem_same(const void *a, const void *b, u32 n);
u32 strlen(const char *s);
int vsnprintf(char *buf, u32 size, const char *fmt, va_list ap);
int snprintf(char *buf, u32 size, const char *fmt, ...);
/* s behind the n characters in o (cap bytes with the NUL): the new length */
u32 str_add(char *o, u32 n, u32 cap, const char *s);
const char *file_base(const char *p);       /* a path's file name */
u32 hex_digit(char c);                      /* its value; 99 for any other character */

/* Fixed-size context images: no alignment prologue or byte tail. Like
 * memcpy above, assumes non-overlapping ranges and DF clear on entry. */
static inline void copy_dwords(void *dst, const void *src, u32 count)
{
    __asm__ volatile("rep movsl" : "+D"(dst), "+S"(src), "+c"(count) :: "memory");
}

/* pci.c: PCI configuration space (a register's dword) */
u32 pci_read(u32 bus, u32 dev, u32 fn, u32 reg);
int pci_present(void);
void pci_write(u32 bus, u32 dev, u32 fn, u32 reg, u32 v);
/* the function of the bus after devfn (dev << 3 | fn; -1 to start), -1 at the end */
int pci_next(u32 bus, int devfn);

/* console.c */
void con_init(int debugcon);
void kprintf(const char *fmt, ...);
NORETURN void panic(const char *fmt, ...);

/* cpu.c */
/* From edi on, the layout is the VMM's Client_Reg_Struc (V86 frames). */
struct regs {
    u32 gs, fs, es, ds;
    u32 vec;
    u32 edi, esi, ebp, esp0, ebx, edx, ecx, eax;
    u32 err;
    u32 eip, cs, eflags;
    u32 esp, ss;                    /* only from ring 3 or V86 */
    u32 v86_es, v86_ds, v86_fs, v86_gs; /* only from V86 */
};
/* isr.asm pushes the saved registers before the CPU frame. */
_Static_assert(__builtin_offsetof(struct regs, vec) == 16, "interrupt vector");
_Static_assert(__builtin_offsetof(struct regs, edi) == 20, "VMM client registers");
_Static_assert(__builtin_offsetof(struct regs, eax) == 48, "saved EAX");
_Static_assert(__builtin_offsetof(struct regs, eip) == 56, "interrupt return");
_Static_assert(__builtin_offsetof(struct regs, v86_es) == 76, "V86 selectors");
_Static_assert(sizeof(struct regs) == 92, "full V86 frame");

/* a general register by its number in an instruction */
static inline u32 *reg32(struct regs *r, u32 n)
{
    switch (n & 7) {
    case 0: return &r->eax;
    case 1: return &r->ecx;
    case 2: return &r->edx;
    case 3: return &r->ebx;
    case 4: return &r->esp;
    case 5: return &r->ebp;
    case 6: return &r->esi;
    }
    return &r->edi;
}
/* a protected-mode client's selectors where a VxD looks for them */
static inline void pm_sels_to_v86(struct regs *r)
{
    r->v86_es = (u16)r->es;
    r->v86_ds = (u16)r->ds;
    r->v86_fs = (u16)r->fs;
    r->v86_gs = (u16)r->gs;
}
/* AL, AX or EAX: what an IN of size bytes loads */
static inline void set_acc(u32 *eax, int size, u32 v)
{
    u32 keep = size == 1 ? ~0xFFu : size == 2 ? ~0xFFFFu : 0;
    *eax = (*eax & keep) | (v & ~keep);
}
#define EFL_CF 0x1
#define EFL_TF 0x100
#define EFL_IF 0x200
#define EFL_OF 0x800
#define EFL_IOPL3 0x3000
#define EFL_NT 0x4000
#define EFL_VM 0x20000
#define EFL_AC 0x40000
#define EFL_ID 0x200000
void gdt_init(void);
u64 seg_desc(u32 base, u32 limit, u8 access, u8 flags);
void gdt_set(int idx, u64 desc);
#define GDT_FIRST_FREE 16                       /* GDT entries from here are for VxDs (12-14: the APM BIOS, apm.c) */
u16 gdt_alloc(u64 desc);                   /* 0 if the GDT is full */
int gdt_free(u16 sel);
u64 gdt_get(u16 sel);                     /* 0 for an LDT or unused selector */
#define SEL_KCODE 0x08
#define SEL_KDATA 0x10
#define SEL_LDT 0x30
#define SEL_HOSTCODE 0x3B             /* GDT 7, DPL 3: DPMI host stubs */
void idt_init(void);
void tss_set_esp0(u32 esp0);
u32 tss_get_esp0(void);
int isr_dispatch(struct regs *r);
void dump_regs(const struct regs *r);

/* pic.c */
void pic_init(void);
#define IRQ_BASE 0x50                 /* as in Windows 9x: INT 20h is VxD calls */

/* mm.c */
void mm_init(void);
MUST_USE u32 frame_alloc(void);             /* 0 if no frame may be taken */
u32 frame_must(void);                       /* boot code: panics instead */
void frame_free(u32 phys);
u32 mm_free_frames(void);
u32 mm_spare_frames(void);                  /* the same without what the disk cache has borrowed */
MUST_USE u32 frame_alloc_raw(void);         /* a frame for the disk cache to borrow, not zeroed; or 0 */
u32 bc_borrowed(void);                      /* bcache.c: how many it has */
int bc_room(u32 n);                         /* the same in the background, for a caller that can wait; 1: a request goes */
int bc_reclaim(u32 n);                      /* ... they go back, n or more if possible; 1 if any did */
u32 mm_reserve(u32 pages);                  /* linear memory without frames; 0 if no room */
int mm_page_in(uptr lin);                   /* a page of it gets a zeroed frame; 0: none left */
void mm_page_out(uptr lin);
u32 mm_total_frames(void);
u32 mm_top_frame(void);
int mm_lazy_fault(uptr lin);                /* first touch of the kernel's own LAZY data */
u32 mm_lin_to_phys(uptr lin);                /* ~0 if not mapped */
int mm_frame_is_ram(u32 f);
MUST_USE u32 frame_alloc_contig(u32 n);     /* 0 if no run of n frames */
MUST_USE u32 frame_alloc_xms(u32 n);        /* same, low in the top free run */
void frame_free_contig(u32 phys, u32 n);
u32 mm_largest_free_run(void);
int mm_map_user(uptr lin, u32 phys, int writable);  /* 0 if no memory */
int mm_is_device(u32 lin, u32 n);
u32 mm_page_flags(uptr lin);
void mm_remap(uptr lin, u32 phys, u32 flags);
u32 *mm_ptes(uptr lin);                                 /* the page table that lin is in */
void mm_flush(void);                                    /* the CPU forgets its page table entries */
int mm_map_user_cache(uptr lin, u32 phys, u32 cache);   /* writable, PTE bits PWT/PCD from cache */
int mm_block_move(u32 dst, u32 src, u32 n);           /* INT 15h AH=87h for V86 code */
u32 mm_unmap(uptr lin);                     /* returns the frame, or 0 */
u32 mm_map_demand_n(uptr lin, u32 n, int writable, int committed);  /* n pages zeroed on first touch: how many were mapped */
void mm_unmap_n(uptr lin, u32 n, int free_frames);  /* n pages; their frames freed if free_frames */
int mm_commit(uptr lin, u32 n, u32 spare);  /* promise frames to n pages; 0 if short */
u32 mm_commit_run(uptr lin, u32 n, u32 *committed);
void mm_decommit(uptr lin, u32 n);          /* frames and promises back */
int mm_fault(uptr lin, int user);           /* the same; user: a program's own fault */
void mm_pins_clear(void);                   /* the kernel was entered from a program */
int mm_pinned(uptr lin);                    /* the kernel works on that page for a program */
int mm_user_hold(uptr lin, u32 n, int write);  /* a transfer's buffer: in memory, and kept */
u32 *mm_pte_ptr(uptr lin);                  /* swap.c: the entry in the running context */
void mm_pte_to_swap(u32 *pte, u32 slot);    /* swap.c: the page is in slot now, its frame freed */
int mm_pte_pinned(u32 pte);
/* fmap.c: pages of files (program images, views of file mappings) */
int mm_file_pages_init(void);
u32 mm_pages_to_file(uptr lin, u32 n, u32 id);
int mm_pte_clean_file(u32 pte);             /* an unwritten copy of a file's page: may just go */
int mm_pte_swapped(u32 pte);                /* in the swap file */
int mm_pte_files(u32 pte);                  /* still what the file holds (not read, or not written) */
void mm_pte_to_file_again(u32 *pte);        /* and goes */
int fmap_read(u32 id, uptr lin, void *dst);   /* a page of segment id into dst: 0 or -1 */
void fmap_probe(u32 id, uptr lin);           /* what fmap_read would read (kio.c) */
void fmap_touch(struct regs *r, uptr lin, u32 npages);     /* fmap.c: vendor API 326h */
void fmap_unref(u32 id);
int fmap_rereadable(u32 id);
u32 fmap_pages_read(void);
u32 fmap_page_error(uptr lin);              /* a fault nobody took: W98RW_EXC_* bits (common/vendor/process.h) */
void fmap_disc(struct regs *r, uptr lin);   /* vendor API 329h */
u32 swap_dropped(void);                     /* clean pages of files given up instead of written */
struct regs;
void fmap_vendor(struct regs *r, u32 lin, u32 npages);  /* dpmi.c: 306h-308h on a block of the caller's */

/* swap.c: paging to disk (docs/SWAP.md) */
void swap_init(void);
void klog_init(void);                       /* klog.c: the log file C:\W98RW.LOG */
void klog_timer(void);
void klog_sync(void);
void klog_panic(void);
int klog_on(void);
void con_ring_shrink(u32 *from, u32 *to);   /* console.c */
void klog_vendor_call(struct regs *r);
int swap_active(void);                      /* the swap file may be used (made or not) */
int swap_read(u32 slot, u32 frame);         /* a page of the file into frame: 0 or -1 */
void swap_probe(u32 slot, u32 pages);       /* what swap_read would read (kio.c), with the slots after it */
int swap_make_free(u32 want, int may_open); /* pages out until want frames are free; 1 if they are */
int swap_prepare_part(struct regs *r, u32 need);    /* a part of making it, or growing it for need pages: 1 if there is more, -1 r waits */
void swap_timer(void);
int swap_prepare_for(u32 need);             /* and grown so that need pages can be promised; 1 if they can */
u32 swap_backing(void);                     /* free slots that back promises (mm.c) */
int dpmi_swap_possible(void);               /* the desktop's pages may go out now */
u32 mm_commit_frames(void);                 /* what may be promised, the swap file's room with it */
int mm_overcommitted(void);
void swap_slot_free(u32 slot);
int swap_used(void);                        /* a page is in the file */
u32 swap_total_pages(void);
u32 swap_free_pages(void);
u32 swap_made_pages(void);                  /* 0: not made yet */
u32 swap_limit_pages(int count, int *more); /* the size it may grow to; more: call again, the drive's room is being counted */
/* dpmi.c: the next page of the desktop's memory to go out; live: it is in
 * the running page tables (INVLPG); *lin its address */
u32 *dpmi_swap_victim(uptr *lin, int *live);
extern volatile u32 irq_events;            /* hardware interrupts but the timer (cpu.c) */
void wake_input_waiters(void);             /* as if such an interrupt came (cpu.c) */
u32 mm_phys_free_frames(void);              /* holding nothing now (with promised ones) */

/* mm.c: kernel mappings for VxDs */
void mm_map_pt(uptr lin, u32 pt);           /* a 4 MiB alias of a page table (0: unmap) */
u32 mm_map_device(u32 phys, u32 len);       /* memory-mapped I/O; 0 if no room */
void mm_swap_pdes(u32 *save, const u32 *load, u32 first, u32 n);
void mm_free_pdes(u32 *pdes, u32 n);
u32 mm_lin2phys(uptr lin);                  /* 0xFFFFFFFF if not mapped */
int mm_directory_pair(u32 lin, u32 phys);
int mm_ring3_range(uptr lin, u32 n, int write);   /* every page ring 3's to read (write), any address */
int mm_mapped_range(uptr lin, u32 n);       /* n bytes below the kernel, all mapped */
u32 mm_pte_get(uptr lin);                   /* the page table entry, 0 without a table */
int mm_pte_set(uptr lin, u32 v);            /* 0 if no memory for a page table */
void mm_user_range(uptr lin, u32 len);    /* system pages behind a DPL 3 selector */
void mm_kernel_range(uptr lin, u32 len);  /* undoes mm_user_range */
#define LZ4_WORK (4u + (4096u << 2))
u32 lz4_pack(const u8 *src, u32 n, u8 *dst, u32 cap, u32 *work);   /* lz4.c: size, 0 if over cap */
int lz4_unpack(const u8 *src, u32 n, u8 *dst, u32 out);  /* 0, or -1 if damaged */
u32 mm_pte_out(u32 *pte);                   /* a page of the desktop goes out (dpmi.c): its frame or 0 */
int mm_pte_in(u32 *pte, u32 *frame);        /* and comes back: 1 if *frame is to be filled */
int mm_pte_is_out(u32 pte);
int mm_user_access(uptr lin, int write);    /* a mapped page ring 3 may read (write) */
u32 mm_written(uptr lin, u32 n, u32 *at, u32 room, int clear);
void mm_set_access(uptr lin, u32 n, int on); /* closes pages to the program that has them, or opens them */
/* n bytes at a end below the kernel */
static inline int below_kernel(uptr a, u32 n) { return a < 0xC0000000u && n <= 0xC0000000u - a; }
int mm_user_ok(uptr lin, u32 n, int write);  /* n bytes of a program's memory (none: yes) */
int mm_bring(struct regs *r, uptr lin);     /* cold.c: one page the same way, wherever it is */
int mm_on_disk(uptr lin);
int mm_user_wait(struct regs *r, uptr lin, u32 n);  /* before it: they come back from the disk while others run */
u32 mm_user_share(uptr lin, u32 len);       /* system pages ring 3 may use (Win9x arena) */

/* heap.c */
MUST_USE void *heap_alloc(u32 n, int zero);
int heap_free(void *p);
u32 heap_size(void *p);
MUST_USE void *heap_realloc(void *p, u32 n, int zero);
u32 heap_used(void);

/* le.c: LE (VxD) images */
#define LE_MAX_OBJ 16
struct le_image {
    char name[13];
    u32 nobj;
    u32 base[LE_MAX_OBJ], size[LE_MAX_OBJ], frames[LE_MAX_OBJ], flags[LE_MAX_OBJ];
    u32 ddb;                                /* linear address of the DDB */
    u32 mflags;                             /* module flags: 38000h = dynamic VxD */
    u32 eip_obj, eip;                       /* the entry point: a real-mode part's (rminit.c), 0 if none */
};
int le_load(const u8 *file, u32 len, const char *name, struct le_image *img);
void le_unload(struct le_image *img);         /* frees the objects */
void le_open_to_ring3(void);                  /* every VxD's objects ring-3 accessible, from now on */
void vmm_open_to_ring3(void);                 /* VxD memory is user accessible from now on */

/* vmm.c: VMM services for VxDs */
extern int vmm_active;
struct vm;
void vmm_init(struct regs *init);
void vmm_client_enter(struct regs *r);
extern int vmm_in_real_init;                /* a VxD's real-mode initialisation runs (rminit.c) */
void vmm_guard_fault(const struct regs *at, const char *why);  /* returns unless it was the mini-VDD's call */
int vmm_nesting(void);                      /* V86 code runs inside a VxD call */
void vmm_int20(struct regs *r);
void vmm_int2e(struct regs *r);                 /* a kernel function by number from a VxD */
int vmm_v86_int(struct regs *r, u8 vec);
enum { FAULT_V86, FAULT_PM, FAULT_VMM, FAULT_MODES };
int vmm_fault(struct regs *r, int mode);    /* vmmfault.c: 1 if a VxD's fault handler took it */
int vmm_nmi(struct regs *r);                /* 0: no VxD is interested */
void vmm_nmi_events(void);
int vmm_invalid_page(struct regs *r, uptr lin);     /* 1: a VxD mapped something, again */
int vmmv86_fault(uptr lin);                 /* vmmv86.c: a page a VxD fills in when it is touched */
void vmmv86_vm_created(struct vm *v, const struct vm *parent);
extern u32 vmm_idle_procs;                  /* vmmsched.c */
void vmm_idle(void);
int vmm_int2f(struct regs *r);
int vmm_vm_room(struct vm *v);      /* before a new VM: a page for its control block */
void vmm_vm_created(struct vm *v);
void vmm_vm_destroyed(struct vm *v);
void vmm_io_traps(struct vm *v);            /* v's VxD port trapping into the TSS */
u32 vmm_high_linear(struct vm *v);
uptr vmm_global_v86(u32 n);           /* global V86 data for the kernel (0: no room) */
void vmm_gv86_close(void);            /* initialisation over: the loader keeps what was used */
void dpmi_v86_reserve(void);          /* the DPMI host's global V86 data (VBE table) */

/* mm.c: VM address spaces */
MUST_USE u32 frame_alloc_aligned(u32 n, u32 align, u32 phase, u32 limit);
u32 mm_vm_pt(void);
void mm_set_vm_pt(u32 pt);

/* vm.c: virtual machines (VM 1 is the DOS that loaded us) */
#define MAX_VMS 8
enum { VM_FREE, VM_READY, VM_BLOCKED, VM_PARKED, VM_ZOMBIE };
struct pit {                    /* virtual PIT channel 0 (vtd.c) */
    u32 period, acc;            /* PIT counts; acc = counts since the last tick */
    u16 latch, wlo;
    u8 mode, rw, wflip, rflip, latched, stopped;
};
/* vmouse.c: the INT 33h mouse a DOS window's VM sees */
struct vmouse {
    /* the program's state (INT 33h AX=15h-17h save and restore this part) */
    u8 used;                    /* the program reset the driver */
    s8 shown;                   /* 0 shown, below 0 hidden (AX=01h/02h) */
    u8 buttons, ranges_set;
    s16 x, y;                   /* virtual screen coordinates */
    s16 minx, maxx, miny, maxy;
    s16 mick_x, mick_y;         /* motion since AX=0Bh, in mickeys */
    s16 raw_x, raw_y;           /* all the motion: SI, DI for the handler */
    s16 frac_x, frac_y;         /* motion not yet a whole coordinate (x8) */
    u16 ratio_x, ratio_y;       /* mickeys per 8 coordinates (AX=0Fh) */
    u16 smask, cmask;           /* text cursor: screen and cursor mask */
    u16 h_mask, h_off, h_seg;   /* the event handler (AX=0Ch) */
    u16 press_n[3], press_x[3], press_y[3];
    u16 rel_n[3], rel_x[3], rel_y[3];
    u16 sens[3], thresh, page;
    s8 wheel;                   /* wheel steps since AX=03h (BH) */
    u8 pad;
    /* the driver's own */
    u8 drawn, in_handler;
    u16 owner_psp;              /* the program that reset it */
    s8 ev_wheel;
    u8 nq;                      /* more calls of the handler waiting, oldest first */
    struct { u16 ev, buttons, x, y; } q[8];
    u32 cell, cell_saved, cell_drawn;   /* the text cursor's cell and its words */
    struct regs saved;          /* the VM, while the handler runs */
};
#define VMOUSE_STATE __builtin_offsetof(struct vmouse, drawn)   /* the program's state (AX=15h) */

struct dpmi_host;
/* An FPU image as the kernel keeps it: FXSAVE's 512 bytes (16-byte
 * aligned) on a CPU with FXSAVE, so SSE's MXCSR and XMM registers go with
 * the thread, else FNSAVE's 108 bytes at its start (vm.c). */
#define FPU_IMG 512
struct vm {
    u32 id, state, parent;
    struct regs regs;           /* while not running */
    u32 pt;                     /* page table for 0-4 MiB */
    u32 priv_lin, priv_pages;       /* private conventional memory ... */
    u32 priv[10];                   /* ... its frames, by the 64 KiB of the address (conv_alloc) */
    u32 shadow[8];              /* text video memory while not focused */
    u8 *inst;                   /* instance data while not running */
    u8 io_wait;                 /* given up for the disk (kio.c): 1, 2 also until a Win32 thread can run */
    u8 computes;                /* the last time it ran it took its whole slice */
    u32 io_gen;                 /* ... kio_gen then */
    u32 commit;                 /* its DOS program's commit goes on: the state (kfsw32.c), else 0 */
    u32 room;                   /* its DOS program's write waits for the cache: likewise */
    u8 vbase[2], icw1[2], step[2], vimr;    /* vpic.c */
    u8 rd_isr;                  /* bit per PIC: reads of port 20h/A0h give the ISR (OCW3) */
    u8 tick_pending, kbd_pending, kbd_isr;
    u8 tick_isr;                /* a timer IRQ in service: 1 virtual, 2 also at the PIC */
    u8 tick_last;               /* the last IRQ delivered was the timer's */
    u32 tick_at;                /* when tick_isr was set (vtd_ms) */
    struct { u32 sp, at; u16 ss; } tick_in[4];  /* timer interrupts it has not returned from (tick_room) */
    u16 virr, visr, vmask;                  /* vpicd.c: IRQs VxDs virtualize */
    u32 iret_ret[16];                       /* where an IRET_Proc IRET goes */
    u8 kq[16], kq_r, kq_n, klast;           /* keyboard bytes (vkd) */
    u8 crtc_idx, vflip, crtc[32];           /* CRTC while not focused */
    u8 polled;                  /* it asked for a key and the others ran (vm_int16) */
    u8 vga_bios;                            /* the BIOS sets a mode, a mini-VDD watches */
    u8 tdac_idx, tdac_sub;                  /* DAC reads in a window in text mode (vvga_text_dac) */
    u8 tdac_widx, tdac_wsub, tregs_ok;      /* text mode in a window: DAC writes, registers set up */
    u8 tseq_idx, tgc_idx, tatt_idx, tatt_ff, tmisc;
    u8 tseq[8], tgc[16], tatt[32];          /* sequencer, graphics, attribute registers (read back) */
    u8 tdac[768];                           /* the text modes' DAC as the program wrote it */
    struct pit pit;
    u8 fpu_valid;
    u8 fpu[FPU_IMG] __attribute__((aligned(16)));
    u8 *fpu_at;                 /* its image when not in fpu: the running thread's (vm_fpu_switch) */
    u8 dosbox;                  /* has a window in the GUI (display owner) */
    u8 wants_full;              /* set a graphics mode in a window: waits */
    u8 wants_vcpi;              /* a program that got no VCPI in its window soon ended (vm_vcpi_end) */
    u16 vcpi_psp;               /* the program that asked for VCPI in a window, 0 none */
    u32 vcpi_at;                /* ... when (vtd_ms) */
    u8 scr_seen[12];            /* screen state at the last AL=06h read */
    struct vmouse ms;           /* INT 33h (vmouse.c) */
    struct vvga *vga;           /* graphics in its window (vvga.c), or NULL */
    u8 suspended;               /* Suspend_VM count: not scheduled while set */
    u8 close_req;               /* Close_VM: 1 its programs are to end, 2 they are ending (vm_close) */
    u16 root_psp;               /* the PSP it was created with: its programs are that one's children */
    u32 close_at;               /* when close_req changed (vtd_ms) */
    /* for VxDs (vmmsched.c) */
    u8 must, must_pend;         /* _EnterMustComplete count, what waits for its end */
    u8 fg_only;                 /* without VMStat_Background: runs with the focus or in a window */
    u8 idled;                   /* gave its time away since the last look */
    s32 slice_adj;              /* PIT counts its next slice is longer */
    struct dpmi_host *dh;       /* its DPMI client's host (dpmi.c), or NULL */
    /* a Windows program it starts (winexec.c) */
    u8 wx_state;                /* 0 none, 1 asked (its window sees flag 80h), 2 taken, 3 answered */
    u16 wx_flags;               /* WX_* */
    u16 wx_err;                 /* the answer: 0 started (or ended), else a DOS error */
    u32 wx_code;                /* ... the exit code, when it was waited for */
    u16 wx_ret_cs, wx_ret_ip;   /* an INT 21h that reached DOS's handler returns here */
    u16 wx_len;                 /* bytes in wx_text */
    char wx_text[400];          /* program, arguments, folder, each ended by a zero */
    /* a Win32 process runs its program (dosstd.c) */
    struct dstd *std;           /* the standard handles and the exit code, or NULL */
    u8 std_wait;                /* it waits for that process */
    /* INT 2Fh AX=1681h/1682h: a critical section (no switch to other VMs) */
    u8 crit;                    /* nesting count */
    u32 crit_at;                /* when it began (vtd_ms) */
    /* INT 2Fh AX=168Eh: titles for its window */
    u8 title_gen;               /* counts changes (screen header byte 12) */
    u16 app_title_psp;          /* the program that set app_title */
    char app_title[80], vm_title[32];
};
extern struct vm vms[MAX_VMS];
/* ems.c: EMS 4.0 and upper memory blocks for every VM */
void ems_init(void);
int ems_ram_page(uptr a);                   /* a UMB or EMS page frame page */
#define EMS_UPPER_END 0xF0
void ems_pages_unused(int mark[EMS_UPPER_END]); /* 1 for each upper memory page with nothing in it */
int ems_vm_fork(struct vm *p, struct vm *c);
void ems_vm_gone(struct vm *v);
u8 vcpi_call(struct regs *r);
void vm_wants_vcpi(struct regs *r);
void vm_vcpi_end(u16 psp);
void vm_prog_end(u16 psp);              /* a DOS program ends (INT 21h 4Ch, INT 20h) */
int vm_int2f_pm(struct regs *r);        /* INT 2Fh AX=1681h/1682h/168Eh from a DPMI client */
void vm_vcpi_dpmi(void);         /* a DPMI client starts in this VM */      /* a program ends (INT 21h 4Ch, INT 20h) */
/* winexec.c: Windows programs started from DOS VMs */
#define WX_WAIT 1                   /* the caller waits until it ends */
#define WX_SHELL 2                  /* START: a document or a program by name, as the shell opens it */
#define WX_INT21 4                  /* INT 21h AX=4B00h (else INT 2Fh AX=D912h) */
#define WX_SHOW 0xF0                /* START's window: 10h minimized, 20h maximized, 30h restored */
void winx_init(void);
int winx_int21(struct regs *r);           /* V86 INT 21h instruction */
int winx_int21_entry(struct regs *r);     /* at DOS's handler, the IRET frame on the stack */
u32 winx_api(struct vm *t, u32 fn, struct regs *r, uptr es_base, uptr ds_base, int pm);
void winx_reset(struct vm *v);
void winx_by_stub(struct regs *r);          /* at DOS's handler: the call is made again at an INT 21h instruction */
/* dosstd.c: a DOS program's standard handles that are a Win32 process's */
int dstd_int21(struct regs *r);             /* V86 INT 21h instruction */
void dstd_int21_entry(struct regs *r);      /* at DOS's handler, the IRET frame on the stack */
int dstd_redir(struct regs *r, u8 fn, u32 esdi, u32 dta, int *k);
u32 dstd_api(u32 fn, struct regs *r);       /* INT 2Fh AX=D919h-D91Bh */
void dstd_vm_gone(struct vm *v);
void dstd_vendor_call(struct regs *r);      /* vendor API 490h-493h */
void vm_text_start(struct vm *v, const u16 *cells, u32 cx, u32 cy);
/* vmclip.c: the clipboard of DOS programs (INT 2Fh AX=17xxh) */
int vmclip_call(struct regs *r, uptr es, u32 bx);
void vmclip_vm_gone(struct vm *v);
u32 vmclip_api(u32 fn, struct regs *r, uptr es_base, uptr ds_base, int pm);
int vm_fault_exit(struct regs *r, u32 vec);   /* a DOS VM's fatal V86 fault: it ends */
int vm_irq_owed(void);
u16 pic_pending(void);
void vm_irq_kernel(u32 irq, int in_vxd);  /* vcpi.c: INT 67h AH=DEh */
void pic_bases(u8 master, u8 slave);      /* pic.c */
extern u32 ems_stats_calls;
extern struct vm *vm_cur, *vm_focus;
static inline int vm_alive(const struct vm *v) { return v->state != VM_FREE && v->state != VM_ZOMBIE; }
extern u32 vm_count;
void vm_init(void);
void vm_map_low_all(uptr lin, u32 phys);
void vm_inst_mod16(uptr lin, u16 clear, u16 set);  /* an instance word, in every VM */
void vm_inst_put(uptr lin, const void *src, u32 n); /* instance bytes, in every VM */
int vm_any_in_dos(void);                /* some VM is inside a DOS call */
int vm_peer_computes(void);             /* another VM does not wait for anything */
void vm_raise(struct regs *r, u32 irq);
void vm_deliver_pending(struct regs *r);
int vm_busy_above(struct vm *v, u32 irq);  /* a more urgent virtual line in service */
u16 vm_in_service(const struct vm *v);  /* its lines in service, bit per IRQ, bit 2 the cascade */
u16 vm_requested(const struct vm *v);   /* its lines requested and not yet delivered */
void vm_irq0(struct regs *r);
void vm_tick_waits(void);           /* before a wait in ring 0: an IRQ 0 being handled ends at the PIC */
void vm_irq1(struct regs *r);
void vm_irq_kernel(u32 irq, int in_vxd);    /* an IRQ while ring-0 code waits */
int vm_nm(struct regs *r);                  /* #NM: lazy FPU switch */
void vm_fpu_switch(u8 *save, u8 *save_valid, const u8 *load, u8 load_valid);
void vm_fpu_detach(void);                  /* before threads' images move or are cleared (dpmi.c) */
void vm_yield(struct regs *r);
int vm_suspend(struct vm *v, int on);      /* Suspend_VM/Resume_VM: 1 if done */
int vm_close(struct vm *v);                /* Close_VM: 1 if it will end */
int vm_dos_gate(struct regs *r, u32 rewind);
int vm_int28(struct regs *r);
int vm_int16(struct regs *r);
int vm_int2f(struct regs *r);
int vm_win_version(struct regs *r);         /* INT 2Fh 1600h, 160Ah as in a Windows 98 DOS box; 1 if it was one */
int vm_int10(struct regs *r);
int vm_want_full(struct regs *r);
int vbe_int10(struct regs *r);   /* 4F01h: the window function made IF-safe */
int vga_mode_int10(struct regs *r);         /* a mode set that a mini-VDD watches */
/* VGA ports a mini-VDD took over (VDD_Takeover_VGA_Port) */
void vm_vga_taken(u32 ports);               /* bit n: 3C0h + n */
int vm_mode_set_begin(u8 vec, u32 eax);     /* the kernel calls the BIOS itself: around the call */
void vm_mode_set_end(void);
u8 vm_vga_byte(struct vm *v, u16 port, int out, u8 val);    /* the VDD's own handling */
u8 vdd_port(struct vm *v, u16 port, int out, u8 val);       /* the taker's, or the VDD's */
int vdd_ports_taken(void);
void vm_api_pm(struct regs *r, uptr es_base, uptr ds_base);  /* INT 2Fh AH=D9h from a DPMI client */
void vm_owner_gone(void);                  /* the DPMI client ended */
u8 *vm_inst(struct vm *v, uptr a);          /* an instance byte of any VM */
void vm_add_instance(uptr a, u32 len);      /* V86 memory each VM has its own copy of */
u16 vm_psp(void);                           /* the current VM's current PSP (0: unknown) */
u8 *vm_text(struct vm *v, u32 off);         /* a byte of its text video memory (B8000h + off) */
void vm_text_dirty(struct vm *v, u32 off);  /* tell the DOS window it changed */
struct vm *vm_display_owner(void);          /* the GUI, or NULL */
int vm_display_depth(void);                 /* GDI override, or 0 at startup */
u32 vm_display_res(void);                   /* GDI override, height << 16 | width, or 0 */

/* vvga.c: the virtual VGA of a DOS window's VM */
struct vvga {
    u32 frame[64];              /* planes 0-3, 16 pages each; chain-4: 0-15 linear */
    u8 on, mode, kind, dirty, ch;
    u16 mw, mh;                 /* the mode's size (the BIOS's view) */
    u16 fw, fh;                 /* the size of the last picture */
    u8 misc, seq_idx, seq[5], gc_idx, gc[9];
    u8 att_idx, att_pas, att_ff, att[21];
    u8 dac_mask, dac_state, dac_widx, dac_wsub, dac_ridx, dac_rsub;
    u8 dac[768];
    u8 latch[4];
    u32 kframe[16];             /* pages the kernel touched (vvga_kfault) */
    u16 kmask;                  /* which of them are mapped now */
    u8 kplane[16];              /* the plane each was filled from */
    u8 pm_full;                 /* a DPMI client drew planar and got the full screen (vvga_fault) */
};
int vvga_mode_ok(u8 mode);
int vvga_set_mode(struct vm *v, u8 mode);   /* INT 10h AH=00h in a window; 0: no memory */
void vvga_off(struct vm *v);                /* back to a text mode */
int vvga_on(struct vm *v);
void vvga_free(struct vm *v);
void vvga_map(struct vm *v, u32 scratch);   /* its A0000h pages, while not on the screen */
int vvga_fault(struct regs *r, uptr cr2, int pm);   /* #PF in planar video memory (pm: of a DPMI client) */
u16 vm_crtc_port(void);                     /* 3D4h, or 3B4h while the card is monochrome */
int vvga_planar(uptr lin, u32 n);           /* lin..+n is a windowed VM's planar video memory */
void vvga_kwrite(uptr lin, const u8 *src, u32 n);  /* the kernel's copy there, through the write logic */
int vvga_kfault(uptr cr2, u32 err);         /* the same, from kernel code serving the VM */
int vvga_int10(struct regs *r);             /* the BIOS in a virtual graphics mode */
u32 vvga_in(struct vm *v, u16 port);
void vvga_regs(struct vm *v, u8 *seq, u8 *gc, u8 *att, u8 *dac, u8 *misc);  /* copies of them */
void vvga_out(struct vm *v, u16 port, u32 val, int size);
void vvga_status_read(struct vm *v);        /* 3DAh: the attribute flip-flop */
int vvga_changed(struct vm *v);
u32 vvga_frame(struct vm *v, u8 *dst, u32 size, int only_changed);
void vvga_frame_size(struct vm *v, u32 *w, u32 *h);
int vvga_linear_13h(void);                  /* the hardware accepts plain pixel writes */
void vvga_to_hw(struct vm *v);              /* it gets the screen */
int vvga_capture(struct vm *v);             /* it leaves the screen */
int vvga_can_capture(struct vm *v);
u32 vm_scratch(void);

/* vmouse.c */
void vmouse_init(void);
void vmouse_vm_created(struct vm *v);       /* a DOS window's VM: its INT 33h is ours */
int vmouse_deliver(struct regs *r);         /* call the current VM's event handler */
int vmouse_rm_int33(struct regs *r);        /* DPMI 0300h INT 33h done in place: 1 if it was */
void vmouse_abs(struct vm *v, s32 px, s32 py, u32 cell, u8 buttons, s8 wheel);
void vmouse_ps2(s32 dx, s32 dy, s32 dz, u8 buttons);   /* the kernel driver's packet */
void vmouse_focus(struct vm *v, int full);  /* remove or draw the full-screen cursor */
void vmouse_mode_set(struct vm *v);         /* INT 10h AH=00h */
void vmouse_exit(struct vm *v, u16 psp);    /* the program with this PSP ends */
u8 vmouse_flags(struct vm *v);              /* for the DOS window: 1 used, 2 shown */
extern struct regs *vm_frame;

/* vtd.c */
void vtd_init(void);
int vtd_tick(struct vm *v);                 /* 1 if the VM's timer fired */
void vtd_recalc(void);
u32 vm_slice_ms(void);                      /* vm.c: the VMs' time slice */
void vm_set_slice_ms(u32 ms);
void vm_adjust_slice(struct vm *v, s32 ms); /* its slice, or its next one, is longer */
void vm_end_slice(void);                    /* the running VM's slice is over */
extern struct vm *vm_wake_next;             /* picked first at the next switch, or NULL */
void vtd_resync(void);                      /* program the PIT again */
extern u32 vtd_tick_counts;                 /* PIT counts the IRQ 0 that came stands for */
u32 vtd_period_counts(void);                /* how exact VxDs' time-outs are, in PIT counts */
void vtd_arm(void);                         /* the next IRQ 0, for time-outs that changed */
int vtd_far(void);                          /* it may be too far off for a waiting thread */
void vtd_want(void);                        /* one waits: reads the clock and arms */
void vtd_irq0_end(void);                    /* the same at the end of IRQ 0 */
extern u8 vtd_hold;                         /* vtd_arm does nothing now */
u32 vtd_ms(void);                           /* milliseconds since boot */
u32 vtd_ms_irq0(void);                      /* the same, once from each IRQ 0 */
u32 vtd_ms_seen(void);                      /* vtd_ms's last value: no PIT read */
u32 vtd_ms_slack(void);                     /* how far vtd_ms() can be past vtd_ms_seen() */
/* The scheduler's hint page (vendor API 31Ch): one kernel page that
 * KERNEL32 may read, not write, so that Sleep(0) and other yields skip
 * the trip into the kernel when no other thread can run (dpmi.c). */
#include "../common/vendor/bankwin.h"
#include "../common/vendor/clock.h"
struct sched_hint {
    volatile u32 ms;                        /* vtd_ms_seen() */
    volatile u32 slack;                     /* vtd_ms_slack() */
    volatile u32 alone;                     /* thread id + 1 that has nothing to yield to, or 0 */
    volatile u32 due;                       /* then: the first time a waiting thread wakes, or ~0 */
    volatile u32 cad;                       /* Ctrl+Alt+Del presses the kernel took (input.c) */
    volatile u32 stuck;                     /* the Win32 thread id + 1 the watchdog found stuck in a system DLL, or 0 (dpmi.c) */
    volatile u32 input;                     /* the input queue's next event number (input.c, 410h) */
    volatile u32 irqs[16];                  /* interrupts counted per IRQ a ring-3 driver took (as 405h, kdrv.c) */
    volatile u32 power;                     /* APM events posted (apm.c, 462h) */
    volatile u32 turn;                      /* thread id + 1 whose quantum ended in a system DLL, or 0 (327h, dpmi.c) */
    volatile u32 msgsrv;                    /* requests for the message server queued (appy.c) */
    volatile u32 msgsrv_start;              /* bit 0: it does not run and is wanted (472h), HINT_DRIVES */
    volatile struct w98rw_bankwin bank;     /* VFlatD's windows (vflat.h) */
    volatile u32 lent;                      /* HINT_LENT, HINT_SHORT: allocations call 32Ah first */
    volatile u32 cold;                      /* W98RW_COLD_BIT of the messages whose pages are known (cold.c), 0 while none had to go */
    volatile u32 removable;                 /* a file on a removable disk was written to: its close writes it out (kfs.c) */
    struct w98rw_clock clock;               /* the clock as vtd.c last read it: KERNEL32 goes on from there itself */
    volatile u32 dosstd;                    /* what DOS programs want of the processes that run them (dosstd.c) */
    u8 rest[4092 - 28 - 64 - 28 - sizeof(struct w98rw_bankwin) - sizeof(struct w98rw_clock)];  /* the page holds nothing else */
};
#define HINT_LENT 1u                        /* the disk cache has borrowed memory (bcache.c) */
#define HINT_SHORT 2u                       /* the swap file will soon be needed and is not made, or grow (swap.c) */
#define HINT_MSGSRV 1u
#define HINT_DRIVES 2u                      /* drives came or went and nobody told the programs yet (subst.c) */
extern struct sched_hint sched_hint;

/* apm.c: the APM BIOS (battery, standby, suspend) */
void apm_init(void);
void apm_timer(void);                       /* from IRQ 0: the BIOS's events, once a second */
void appy_vendor_call(struct regs *r, u32 ct);  /* vendor API 470h-472h (appy.c) */
void appy_thread_gone(u32 ct);
void appy_client_gone(void);
void apm_vendor_call(struct regs *r);       /* vendor API 460h-463h */
extern int apm_armed;                       /* a Win32 thread waits for power events (318h ECX bit 3) */
u64 vtd_counts(void);                       /* PIT counts since boot */
u32 vtd_elapsed(u32 *last);                 /* PIT counts since *last, interrupts off */
void vtd_speaker_rate(u32 div);             /* the PIT at div counts a sample (0: normal) */
extern u32 spk_period;                      /* the timer period pcspk.c wants, 0: any */
void vtd_add_ms(u32 ms);                    /* the clock jumps ahead */

/* pcspk.c: PC speaker samples by pulse width (and tones). The fast path
 * of IRQ 0 in isr.asm reads this structure: keep the offsets there. */
struct pcspk_fast {
    volatile u32 on;                        /* 1: the carrier runs */
    u8 *ring;                               /* kernel address of the samples (8-bit unsigned) */
    u32 size;                               /* ring bytes */
    volatile u32 pos;                       /* the next sample */
    volatile u32 frac;                      /* low word: fraction of a sample */
    u32 step;                               /* low word: samples a tick, 1/65536ths */
    volatile u32 played;                    /* samples taken since the start */
    volatile u32 k;                         /* fast interrupts a slow one (vtd.c) */
    volatile u32 slow;                      /* slow interrupts (vtd.c's clock) */
    volatile u32 pass;                      /* 1: this IRQ 0 only leaves through the C path */
    u8 table[256];                          /* sample -> PIT count of channel 2 */
    u8 *tap;                                /* the tests: the counts written go here, */
    volatile u32 tap_left;                  /* this many more (vendor API 40Bh) */
};
extern struct pcspk_fast pcspk;
extern u32 pcspk_div;                       /* PIT counts a sample while the carrier runs, else 0 */
void pcspk_vendor_call(struct regs *r);     /* vendor API 406h-40Ah */
void pcspk_timer(void);                     /* from the slow IRQ 0: ends tones */
void pcspk_client_gone(void);

/* vdmad.c */
void vdmad_init(void);
void vdmad_kernel(u32 ch, u32 phys, u32 n, int to_device);   /* a transfer of the kernel's own */
void vdmad_trap(int on);
int vds_call(struct regs *r, u32 dds, u32 (*sel_base)(u16));   /* INT 4Bh AX=81xxh */

/* dpmi.c */
extern struct vm *dpmi_vm;
int dpmi_rm_vector_orig(u8 v, u16 *seg, u16 *off);  /* RM vector before the client hooked it */
int dpmi_pm_callback_addr(u32 i, u16 *sel, u32 *off);
u32 dpmi_sel_base(u16 sel);
void *dpmi_pm_output(struct regs *r, u32 bytes); /* 16-bit PM API ES:DI */
u32 dpmi_map_shared(u32 phys, u32 size, u32 cache, int own);   /* 0 if no room */
u32 dpmi_map_vxd(u32 lin, u32 size);                       /* the same with memory of a VxD */
int dpmi_unmap_shared(u32 lin);
/* VMM's LDT selector services (_Allocate_LDT_Selector and friends) */
u16 dpmi_vxd_ldt_alloc(u64 desc, u32 count, int specific);
int dpmi_ldt_free(u16 sel);
int dpmi_vxd_desc(u16 sel, u64 *desc, int set);
u16 dpmi_ldt_alias(u32 *entries);
int dpmi_v86_frame(struct regs *v);
u16 dpmi_nest_stack(u32 *top);
u16 dpmi_nest_ret(u32 *off);
void vmm_nest_pm_return(struct regs *r);
int dpmi_ss_big(u16 sel);
void dpmi_check_frame(struct regs *r);       /* before a return to a client: a frame the CPU takes */
int dpmi_sys_handler(u8 vec);
u32 vmm_map_phys_user(u32 phys, u32 n);
u32 vmm_mapped_to(u32 phys, u32 last);
int dpmi_debug_trap(struct regs *r);     /* vector 1: watchpoints (INT 31h 0B00h) */
void vdd_pm_api(struct regs *r);                /* vdd.c */
int vflat_available(void);
void vflat_api(struct regs *r);
int vflat_fault(uptr lin);
int vbank_fault(uptr lin, struct regs *r);  /* the same for a window that the driver's code switches */
int vbank_trap(struct regs *r);             /* a single step of vbank_fault's */
int vflat_has(u32 lin, u32 bytes);          /* VFlatD's linear frame buffer */
void vflat_fence(u32 page);                 /* page: a DOS program has the screen; 0: it is back */
void vflat_reset(void);
u32 dpmi_video_reserve(u32 pages);
u32 dpmi_video_ldt(u32 base, u32 limit);
int dpmi_video_client(void);
void dpmi_video_reply(struct regs *r, u32 arg);
int dpmi_video_lock(u32 pg, u32 n);
void dpmi_video_publish(u32 lin, u32 n, u32 dev);
void dpmi_video_unlock(u32 pg, u32 n);
int vmm_pm_api(struct regs *r, u32 i);          /* vmm.c: PM API stub i */
int vmm_pm_api_slot(u32 dev, const char *name); /* name: for id 0; -1 if the device has no PM API */
void dpmi_get_pm_vec(u8 v, u16 *sel, u32 *off);
void dpmi_set_pm_vec(u8 v, u16 sel, u32 off);
void vmm_pm_callback(struct regs *r, u32 i);    /* vmm.c */
int vmm_v86_break(struct regs *r);              /* vmm.c: 1 if a VxD breakpoint */
void dpmi_init(void);
int dpmi_trap(struct regs *r);              /* fault/INT from a ring 3 client */
int dpmi_thread_call(struct regs *r);       /* the same, first of all: a thread waits or wakes one */
void dpmi_kernel_fault(struct regs *r, u32 cr2, u32 err, u32 keip);    /* see cpu.c */
int dpmi_irq(struct regs *r, u8 vec);       /* IRQ while the client runs */
void dpmi_input(void);                              /* a key or the mouse: wakes the thread that looks for it */
void dpmi_input_turn(struct regs *r);               /* after its interrupt: that thread runs, if it may */
int dpmi_tick_due(u32 *due);                        /* when the timer has to come for a thread */
void dpmi_preempt(struct regs *r, u32 now);          /* timer: switch client threads */
int dpmi_ret_trap(struct regs *r);                  /* a debug exception: 1 it was the scheduler's breakpoint */
void dpmi_kernel_tick(void);                        /* ... it came while the kernel waited for the disk */
int dpmi_int2f(struct regs *r);             /* INT 2Fh AX=1687h */
void dpmi_v86_int(struct regs *r, u8 vec);  /* INT n from V86 code */
int dpmi_vm_client(struct vm *v);           /* VM v has a protected-mode client: 1, a 32-bit one: 3 */
void dpmi_vm_switch(struct vm *next);       /* vm.c: next runs now */
u64 dpmi_vm_pages(const struct vm *v);    /* EDX:EAX = not present : allocated */
void dpmi_vm_exit(struct vm *v);            /* vm.c: VM v ends (the running one) */
int dpmi_vif(const struct regs *r);         /* the VM can take an interrupt now */
int dpmi_direct(const struct regs *r);      /* a client at IOPL 3: its own EOIs and port 60h */
int dpmi_rm_irq(struct regs *r, u8 vec);    /* V86 code interrupted: the client's PM handler */
void dpmi_vif_watch(struct regs *r);        /* the timer: a vif left off too long */
int v86_port_in(u16 port, int size, u32 *v);
int v86_port_out(u16 port, int size, u32 v);
int mm_selftest(void);
void mm_init_free(void);                    /* the start is over: its code and data are freed */
int in_kernel_text(u32 eip);                /* the kernel's own code, not a VxD's */

/* cpu.c: I/O permission bitmap */
void io_trap(u16 port, int trap);

/* vpic.c */
void vpic_init(void);
u8 vpic_vector(u32 irq);
int vm_fpu_present(void);                   /* a math coprocessor (or the CPU's own FPU) */
void vm_fpu_copy(struct vm *v, void *buf, int set);    /* v's FPU state, FNSAVE's 108 bytes: out, or in */
u8 vvga_text_dac(u32 i);              /* byte i (index * 3 + R/G/B) of the text modes' DAC */
u32 vpic_prio(u32 irq);                     /* 0 is the most urgent: IRQ 0, 1, 8-15, 3-7 */
/* vpicd.c: VPICD services for VxDs */
int vpicd_hw_int(u32 irq, int in_vm);       /* 1 if a VxD or a VM's virtual PIC takes it */
void vpicd_handler_done(u32 irq);           /* a 16-bit system-VM IRQ handler returned: virtual EOI */
void vpicd_sync_sys(void);                  /* the system VM's direct PIC mask writes for virtualized IRQs */
u16 vpicd_ready(struct vm *v);              /* IRQs requested for v, not masked */
void vpicd_simulate(struct regs *r, u32 irq);   /* one of them into vm_cur */
void vpicd_boot_mask(u16 mask);             /* the PIC masks the BIOS left */
void vpicd_vm_gone(struct vm *v);           /* v ended: its IRQs are free */
int vpicd_eoi(u32 port, u8 v);              /* 1 if the VM's EOI was virtual */
u8 vpicd_mask_read(u32 n, u8 hw);           /* VM reads a PIC mask register */
u8 vpicd_mask_write(u32 n, u8 v);           /* VM writes it; returns what goes to the PIC */
void vpicd_vm_created(struct vm *v, const struct vm *parent);
void vpicd_kernel_line(u32 irq, int on);    /* kdrv.c takes or gives back an IRQ */
void vpicd_kernel_borrow(u32 irq, int on);  /* fdc.c: one of the BIOS's, for a while */
int vpicd_line_busy(u32 irq);               /* a VxD or a VM owns it */
int ata_irq(u32 irq, int in_vm);            /* IRQ 14/15 of the kernel's disks (ata.c) */
int fdc_irq(u32 irq, int in_vm);            /* IRQ 6 while the kernel uses the diskette controller (fdc.c) */
int fdc_due(u32 *due);                      /* vtd.c: when fdc.c wants the clock (vtd_ms); 0 not */
/* console.c: restarts */
void con_settings(void);                    /* W98RW_PANICREBOOT */
NORETURN void kernel_restart(const char *why);   /* log out, then reset */
/* com.c: the serial port (docs/SERIAL.md) */
void com_init(void);
int com_irq(u32 irq);                       /* 1 if it is the port's IRQ */
void com_tick(void);                        /* from the timer: the log out, the port served */
void com_panic(void);                       /* panic(): the log out, polled */
void com_vendor_call(struct regs *r);       /* vendor API 458h-45Dh */
int kbd_inject(const u8 *p, u32 n);         /* scan codes through the 8042 (input.c): 0, no room */
void kbd_queue(u8 b);                       /* one of them */
u32 kbd_queued(void);                       /* those that wait */
void kbd_inject_tick(void);                 /* the timer: the next one goes to the controller */
void input_mouse(s32 dx, s32 dy, s32 dz, u8 buttons);   /* input.c */
extern u16 ata_lines;                       /* the IRQs ata.c took */
extern volatile u8 ata_waiting;             /* a disk request waits with interrupts on */
/* kio.c: reads that do not stop the machine. An entry point that may be
 * repeated sets kio_ctx while it runs: KIO_THREAD a Win32 thread at a
 * point where others may run (rewind: bytes back to the call, eax: its
 * EAX as made), KIO_VMK a VM (the whole VM waits). KIO_GATE runs probe
 * first, then the call, or gives the caller up (ret). */
enum { KIO_NONE, KIO_THREAD, KIO_VMK };
struct kio_ctx { u8 kind, rewind, called; u32 eax; struct regs *r; };   /* r: mm_fault's frame; called: at a function's first instruction */
extern struct kio_ctx kio_ctx;
extern volatile u32 kio_gen;
/* kio_turn's: who gave the others a turn may go on at once, but no wakeup
 * puts it in front of them, else their turn would be over at the next tick */
#define KIO_TURN 0xFFFFFFFFu
static inline int kio_due(u32 gen) { return gen != kio_gen && gen != KIO_TURN; }
extern u8 kio_probing;
#define KIO_CD 0x80                         /* kio dev of CD drive i: KIO_CD + i */
enum { KIO_GO, KIO_AGAIN, KIO_SWITCHED };
void kio_probe_begin(void);
int kio_probe_end(struct regs *r, u32 tries);
#define KIO_GATE(r, probe, ret)                                     \
    do {                                                            \
        if (!kio_ctx.kind)                                          \
            break;                                                  \
        int kio_k_ = KIO_AGAIN;                                     \
        for (u32 kio_t_ = 0; kio_k_ == KIO_AGAIN; kio_t_++) {       \
            kio_probe_begin();                                      \
            (void)(probe);                                          \
            kio_k_ = kio_probe_end(r, kio_t_);                      \
        }                                                           \
        if (kio_k_ == KIO_SWITCHED)                                 \
            ret;                                                    \
    } while (0)
/* As KIO_GATE, for a call whose reads come before anything it changes
 * (or that stops at kio_point first): the call itself is the probe, so
 * when everything is in the cache it runs once, not twice. After a miss
 * it is given up as above, or made again the old way. */
#define KIO_TRY(r, call, ret)                                       \
    do {                                                            \
        if (!kio_ctx.kind) {                                        \
            call;                                                   \
            break;                                                  \
        }                                                           \
        for (u32 kio_t_ = 0;; kio_t_++) {                           \
            kio_missing.n = 0;                                      \
            kio_probing = 1;                                        \
            call;                                                   \
            kio_probing = 0;                                        \
            if (!kio_missing.n)                                     \
                break;              /* all there: it was the call */ \
            int kio_k_ = kio_probe_end(r, kio_t_);                  \
            if (kio_k_ == KIO_SWITCHED)                             \
                ret;                                                \
            if (kio_k_ == KIO_AGAIN)                                \
                continue;                                           \
            call;                   /* the old way */               \
            break;                                                  \
        }                                                           \
    } while (0)
extern struct kio_run { u32 dev, n; u64 lba; } kio_missing;
/* KIO_TRY: the call read everything it needs and now changes things: it
 * goes on for real (0), or stops before any change after a miss (1) */
static inline int kio_point(void)
{
    if (!kio_probing)
        return 0;
    if (kio_missing.n)
        return 1;
    kio_probing = 0;
    return 0;
}
void kio_miss(u32 dev, u64 lba, u32 n);     /* during a probe: not there */
int kio_has(u32 dev, u64 lba, u32 n);       /* a slot holds them */
const u8 *kio_sector(u32 dev, u64 lba);     /* the sector in a slot, NULL */
int kio_take(u32 dev, u64 lba, u32 n, void *buf);  /* from a slot: 1 if it had them */
void kio_forget(u32 dev, u64 lba, u32 n);   /* written: a slot's copy is old */
void kio_drop_all(void);
void kio_timer(void);
int kio_silent(u32 dev);                            /* ata.c: a CD-ROM drive that does not answer: do not ask */
void kio_ended(int read, int result, u32 began);   /* ata.c: a background request ended (began: vtd_ms) */
void kio_fd_ended(int result);              /* fdc.c: a read into the slot of the diskettes ended */
int kio_wait_fd(struct regs *r);            /* kfsw32.c: a diskette's write goes: until it ended */
int kio_off(void);                          /* W98RW_DISKWAIT=OFF */
int kio_fetch(void);                        /* after a probe: what is missing comes in the background (1), kio_gen changes then */
int kio_fetched(u32 gen);                   /* it is there, perhaps after a moment's wait */
int kio_wait(struct regs *r, u32 gen, u32 why);     /* fsdcall.c: KIO_AGAIN or KIO_SWITCHED */
int kio_give(struct regs *r, u32 gen);      /* others run until kio_gen changes: 1, 0 if nobody can */
void kio_wake(void);                        /* it changes */
struct regs *client_disarm(struct regs *r);         /* cpu.c: what a kernel fault goes back to: none, or r again */
int kio_turn(struct regs *r);                      /* kfsw32.c: the others run between two parts of a long write */
int kio_wait_write(struct regs *r, int spin);      /* kfsw32.c: a commit waits for the write-back's request */
int kio_fd_holds(void);                     /* fdc.c: likewise */
int kio_holds_writes(void);                 /* ata.c: hold the write-back's next run */
u32 dpmi_ct_cur(u32 *prio);                 /* the running thread's number and priority */
int dpmi_io_block(struct regs *r, u32 gen, u32 rewind, u32 eax);   /* another thread runs */
int vm_io_block(struct regs *r, u32 gen, u32 rewind, u32 eax, int threads);  /* another VM runs */
int dpmi_peer_computes(void);               /* kfs.c: another thread would go on computing */
int dpmi_host0_ready(void);                 /* vm.c: a Win32 thread can run */
int dpmi_io_wake(struct regs *r);           /* a thread whose read ended runs now: 1; 0 none waits, -1 r may not be preempted */
void vm_io_wake(struct regs *r);            /* ... a VM */
int dpmi_host0_io_done(void);
void kio_irq_wake(struct regs *r);          /* cpu.c: after the drive's interrupt and at ticks */
void dpmi_null_exit(const struct regs *r);      /* cpu.c: the null-pointer page (dpmi.c) */
int dpmi_null_fault(struct regs *r, u32 cr2);
int dpmi_null_step(struct regs *r);
int dpmi_if_step(struct regs *r);
int dpmi_open_step(struct regs *r);         /* cpu.c, OPEN_STEP builds: a single step in open code */
void dpmi_cold_fault(const struct regs *r, uptr at);
/* cold.c: the pages that a window's message had to read */
void cold_begin(void);
void cold_note(u32 key, u32 as, uptr lin);
void cold_ahead(struct regs *r, u32 key, u32 as);
void dpmi_fault_turn(struct regs *r);       /* after it: the turn of others that a tick inside the kernel could not give */
int dpmi_fault_may_wait(const struct regs *r, uptr at, u8 *called);  /* cpu.c: a page fault may wait for the disk */

/* kdrv.c: services for ring-3 drivers (vendor API 400h-40Fh) */
int kdrv_irq(u32 irq);                      /* 1 if a driver took the IRQ */
void kdrv_vendor_call(struct regs *r);
void kdrv_client_gone(void);
void dsound_vendor_call(struct regs *r);    /* dsound.c: a VxD's DirectSound primary (41Dh) */
void dsound_close(void);
void kdrv_suspend(void);                    /* a DOS program takes the machine (dpmi.c) */
void kdrv_resume(void);
/* input.c: keyboard and mouse queues for DirectInput (vendor API 410h-41Fh) */
void input_kbd_skip(void);                 /* the kernel took a key byte (hot keys) */
int input_kbd_byte(u8 b);                   /* a keyboard byte the focused VM gets; 1: Ctrl+Alt+Del, taken */
void input_timer(void);                     /* from IRQ 0 */
extern int input_cad_armed;                 /* a Win32 thread waits for Ctrl+Alt+Del */
int input_irq12(void);                      /* 1 if the kernel's mouse driver took it */
int input_mouse_on(void);
u32 input_next(void);
const void *input_ring(void);                    /* its page */
int cm_io_in_use(u32 port);                 /* cmnode.c: somebody has this port */
u32 cm_irqs_in_use(void);                   /* bit n: IRQ n is somebody's, shared or not */
u16 kdrv_lines(void);                       /* the IRQs ring-3 drivers took */
int kdrv_has_wc_ranges(void);
/* NTSTATUS values of the services that return one */
#define STATUS_SUCCESS 0u
#define STATUS_UNSUCCESSFUL 0xC0000001u
#define STATUS_INVALID_PARAMETER 0xC000000Du
#define STATUS_NOT_SUPPORTED 0xC00000BBu
u32 kdrv_cache_range(u32 lo, u32 hi, u32 len, u32 type);   /* MEMORY_CACHING_TYPE by MTRR: an NTSTATUS */
u32 kdrv_wc_bits(void);                     /* PTE bits for write-combined RAM (else uncached) */

/* gart.c: AGP's GART through the chipset's miniport (docs/cleanroom/gart.md) */
void gart_boot(void);                       /* CONFIGMG, before ntk_boot */
void gart_view_replay(void);                 /* dpmivideo.c's directory view */
void vmm_view_replay(void);
int gart_handle(const void *h, u32 *bus, u32 *devfn);
u32 gart_pages(u32 n, u32 align, u32 flags);
void gart_pages_free(u32 lin);
int vwin32_event_set(u32 h);       /* vxdsys.c: a Win32 event by its ring-0 handle */
u32 gart_svc_register(u32 handler);
u32 gart_svc_reserve(u32 devobj, u32 n, u32 align, u32 *pdev, u32 flags);
u32 gart_svc_commit(u32 lin, u32 off, u32 n, u32 *pdev, u32 flags);
u32 gart_svc_uncommit(u32 lin, u32 off, u32 n);
u32 gart_svc_free(u32 lin);
u32 gart_svc_attributes(u32 lin, u32 *pflags);
void gart_vendor_call(struct regs *r, int as);   /* vendor API 464h-467h */
void gart_as_gone(int as);                  /* -2: all Win32 callers */
u32 vmmpage_reserve(u32 n);
int vmmpage_commit(u32 lin, u32 n);
void vmmpage_decommit(u32 lin, u32 n);

/* ntk.c: the kernel's side of the WDM layer (ntkapi.h) */
struct ntk_dev;
void ntk_add(const struct ntk_dev *d);      /* CONFIGMG: a device with a WDM driver */
void ntk_boot(void);                        /* loads NTKERN.VXD if a device needs it */
struct le_image;
int ntk_links(const struct le_image *img);  /* the VxD links to NTKERN's services */
void ntk_services(void);                    /* loads NTKERN.VXD for them (while starting) */
struct ntk_gart;
int ntk_gart(struct ntk_gart *g);           /* loads a GART miniport (gart.c) */
int ntk_irq(u32 irq);                       /* 1 if NTKERN has the line */
void ntk_tick(void);                        /* from IRQ 0 */
void vmmev_run(void);                       /* vmmev.c: VxD events and time-outs that are due */
int vmmev_next(u32 *due);                    /* when the first of them is due (vtd_ms), 0: none */
void vmmev_run_async(void);                 /* inside a VxD: asynchronous time-outs only */
void vmmev_run_blocked(void);               /* the same while ring 0 blocks inside one */
void ntk_vendor_call(struct regs *r);       /* vendor API 430h-43Fh */
void dioc_vendor_call(struct regs *r);      /* vendor API 440h-447h (dioc.c) */
extern u32 ntk_period;                      /* PIT counts NTKERN's timers want, 0: none */
extern u32 vxd_period;                      /* and VTD_Begin_Min_Int_Period (vxdsys.c), 0: none */
void dpmi_wake_all(void);                  /* Win32 threads waiting run again (VWIN32 events) */
extern u32 mm_period;                       /* PIT counts WINMM's timers want (dpmi.c 31Fh), 0: none */
void input_vendor_call(struct regs *r);
void input_client_gone(void);
void input_suspend(void);
void input_resume(void);

/* xms.c */
void xms_init(void);
u32 xms_free_kb(void);                  /* what XMS and EMS may still give out */
u32 xms_handles_used(void);              /* bit i: handle i + 1 in use */
u32 xms_free_since(u32 used);           /* frees the others: KiB freed */
void xms_vm_gone(const struct vm *v);   /* a DOS VM ended: the blocks its programs left are freed */
u8 *xms_hma_ptr(uptr lin);              /* a byte of the HMA (1 MiB on), whatever the A20 state */

/* v86.c */
NORETURN void v86_enter_dos(void);
int v86_trap(struct regs *r);
int v86_ud(struct regs *r);
typedef void (*v86_callback)(struct regs *r);
void v86_callback_alloc(v86_callback fn, u16 *seg, u16 *off);
int v86_callback_try(v86_callback fn, u16 *seg, u16 *off); /* 0 if none left */
int v86_int_stub(u8 vec, v86_callback fn, u16 *seg, u16 *off);   /* INT vec, then fn */
int v86_port_hooked(u16 port);
void v86_retf(struct regs *r);              /* continue at the stub's RETF */
void v86_iret(struct regs *r);              /* return from an INT hook */
typedef u32 (*port_in_fn)(u16 port, int size);
typedef void (*port_out_fn)(u16 port, u32 val, int size);
void v86_port_hook(u16 port, port_in_fn in, port_out_fn out);
void v86_port_unhook(u16 port);             /* untrapped, no handler */
void v86_port_hook_off(u16 port, port_in_fn in, port_out_fn out); /* not trapped yet */
int v86_port_is(u32 port, port_in_fn in);   /* the port's handler is this one */
/* sndarb.c: the sound card between WINMM and DOS VMs */
void sndarb_init(void);
void sndarb_traps(struct vm *v);
void sndarb_exit(struct vm *v, u16 psp);    /* psp 0: whatever program took it */
void sndarb_vendor_call(struct regs *r);
u32 sndarb_in(u16 port, int size);          /* the arbiter's port handler */
void sndarb_yield(u16 port);                /* a VxD takes the port over */
void v86_reflect(struct regs *r, u8 vec);
extern u32 v86_stats_int, v86_stats_irq, v86_stats_gp;

/* asm */
NORETURN void enter_v86_frame(u32 *frame);
struct jbuf { u32 ebx, esi, edi, ebp, esp, eip; };
int k_setjmp(struct jbuf *j) __attribute__((returns_twice));
NORETURN void k_longjmp(struct jbuf *j, int v);
void k_stack_switch(u32 *save, u32 esp);
#endif
