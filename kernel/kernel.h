/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef KERNEL_H
#define KERNEL_H
#include "types.h"
#include <stdarg.h>

/* lib.c */
void *memset(void *d, int c, u32 n);
void *memcpy(void *d, const void *s, u32 n);
u32 strlen(const char *s);
int vsnprintf(char *buf, u32 size, const char *fmt, va_list ap);

/* console.c */
void con_init(int debugcon);
void kprintf(const char *fmt, ...);
NORETURN void panic(const char *fmt, ...);

/* cpu.c */
struct regs {
    u32 gs, fs, es, ds;
    u32 edi, esi, ebp, esp0, ebx, edx, ecx, eax;
    u32 vec, err;
    u32 eip, cs, eflags;
    u32 esp, ss;                    /* only from ring 3 or V86 */
    u32 v86_es, v86_ds, v86_fs, v86_gs; /* only from V86 */
};
#define EFL_CF 0x1
#define EFL_TF 0x100
#define EFL_IF 0x200
#define EFL_OF 0x800
#define EFL_IOPL3 0x3000
#define EFL_VM 0x20000
#define EFL_AC 0x40000
void gdt_init(void);
void idt_init(void);
void tss_set_esp0(u32 esp0);
void isr_dispatch(struct regs *r);
void dump_regs(const struct regs *r);

/* pic.c */
void pic_init(void);
#define IRQ_BASE 0x20

/* mm.c */
void mm_init(void);
u32 frame_alloc(void);
void frame_free(u32 phys);
u32 mm_free_frames(void);
u32 mm_total_frames(void);
u32 frame_alloc_contig(u32 n);              /* 0 if no run of n frames */
void frame_free_contig(u32 phys, u32 n);
u32 mm_largest_free_run(void);
void mm_map_vm(uptr lin, u32 phys);
int mm_selftest(void);

/* cpu.c: I/O permission bitmap */
void io_trap(u16 port, int trap);

/* vpic.c */
void vpic_init(void);
u8 vpic_vector(u32 irq);

/* xms.c */
void xms_init(void);

/* v86.c */
NORETURN void v86_enter_dos(void);
int v86_trap(struct regs *r);
int v86_ud(struct regs *r);
typedef void (*v86_callback)(struct regs *r);
void v86_callback_alloc(v86_callback fn, u16 *seg, u16 *off);
void v86_retf(struct regs *r);              /* continue at the stub's RETF */
void v86_iret(struct regs *r);              /* return from an INT hook */
typedef u32 (*port_in_fn)(u16 port, int size);
typedef void (*port_out_fn)(u16 port, u32 val, int size);
void v86_port_hook(u16 port, port_in_fn in, port_out_fn out);
void v86_reflect(struct regs *r, u8 vec);
extern u32 v86_stats_int, v86_stats_irq, v86_stats_gp;

/* asm */
NORETURN void enter_v86_frame(u32 *frame);
#endif
