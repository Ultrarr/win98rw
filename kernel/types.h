/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TYPES_H
#define TYPES_H
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed int s32;
typedef signed short s16;
typedef signed char s8;
typedef u32 uptr;
#define NULL ((void *)0)
#define PACKED __attribute__((packed))
#define NELEM(a) (sizeof(a) / sizeof(a)[0])
#define PAGES(bytes) (((bytes) + 4095) / 4096)
#define MUST_USE __attribute__((warn_unused_result))
#define NORETURN __attribute__((noreturn))
/* A rarely called function of a file compiled for speed (KERNEL_HOT in
 * mk/kernel.mk): for size, and away from the busy code. */
#define COLD __attribute__((cold))
/* Called by assembly or by the compiler itself (memcpy): stays a symbol. */
#define USED __attribute__((used))

/* Zeroed data that many machines never use, or not all of it: a page of it
 * gets its memory when it is first touched (mm_lazy_fault, mm.c), so it is
 * not for what runs before mm_init. Data of one group g lies together.
 * V2P does not work on it: mm_lin_to_phys does. */
#define LAZY(g) __attribute__((section(".bss.lazy." #g)))

#define KBASE 0xC0000000u
#define P2V(p) ((void *)((uptr)(p) + KBASE))
#define V2P(v) ((uptr)(v) - KBASE)

/* Port access and the interrupt flag are barriers for the compiler, also
 * where it sees the callers in other files (mk/kernel.mk, -flto): an
 * interrupt or a device's DMA may have changed any memory. */
static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p) : "memory"); }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p) : "memory"); return v; }
static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p) : "memory"); return v; }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p) : "memory"); }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p) : "memory"); return v; }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p) : "memory"); }
/* 1, 2 or 4 bytes, as an instruction of a VM or a program asked for */
static inline u32 in_size(u16 p, int size) { return size == 1 ? inb(p) : size == 2 ? inw(p) : inl(p); }
static inline void out_size(u16 p, u32 v, int size)
{
    if (size == 1)
        outb(p, (u8)v);
    else if (size == 2)
        outw(p, (u16)v);
    else
        outl(p, v);
}
static inline void io_wait(void) { outb(0x80, 0); }
static inline void cli(void) { __asm__ volatile("cli" ::: "memory"); }
static inline void sti(void) { __asm__ volatile("sti" ::: "memory"); }
static inline void hlt(void) { __asm__ volatile("hlt" ::: "memory"); }
static inline u32 read_cr0(void) { u32 v; __asm__ volatile("mov %%cr0,%0" : "=r"(v)); return v; }
static inline void write_cr0(u32 v) { __asm__ volatile("mov %0,%%cr0" :: "r"(v) : "memory"); }
static inline u32 read_cr2(void) { u32 v; __asm__ volatile("mov %%cr2,%0" : "=r"(v)); return v; }
static inline void write_cr3(u32 v) { __asm__ volatile("mov %0,%%cr3" :: "r"(v) : "memory"); }
static inline void invlpg(uptr a) { __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory"); }

/* interrupts off, for a stretch that may already have them off */
static inline u32 irq_off(void) { u32 f; __asm__ volatile("pushfl; popl %0; cli" : "=r"(f) :: "memory"); return f; }
static inline void irq_restore(u32 f) { if (f & 0x200) sti(); }
static inline void wbinvd(void) { __asm__ volatile("wbinvd" ::: "memory"); }

/* Volatile access to physical/linear memory below the kernel (avoids the
 * compiler treating address 0, the real-mode IVT, as a null pointer). */
#define LAUNDER(a) __asm__("" : "+r"(a))
static inline u16 peek16(uptr a) { LAUNDER(a); return *(volatile u16 *)a; }
static inline u8 peek8(uptr a) { LAUNDER(a); return *(volatile u8 *)a; }
static inline u32 peek32(uptr a) { LAUNDER(a); return *(volatile u32 *)a; }
static inline void poke16(uptr a, u16 v) { LAUNDER(a); *(volatile u16 *)a = v; }
static inline void poke8(uptr a, u8 v) { LAUNDER(a); *(volatile u8 *)a = v; }
static inline void poke32(uptr a, u32 v) { LAUNDER(a); *(volatile u32 *)a = v; }

/* little-endian fields of a file image or a disk sector, at any alignment */
static inline u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static inline u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

/* the low word of a 32-bit register of a 16-bit program */
#define SET16(f, v) ((f) = ((f) & 0xFFFF0000u) | ((u32)(v) & 0xFFFF))
/* memory another party (a host controller) reads or writes is up to date */
static inline void barrier(void) { __asm__ volatile("" ::: "memory"); }
#endif
