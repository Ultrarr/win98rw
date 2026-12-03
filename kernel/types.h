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
#define NORETURN __attribute__((noreturn))

#define KBASE 0xC0000000u
#define P2V(p) ((void *)((uptr)(p) + KBASE))
#define V2P(v) ((uptr)(v) - KBASE)

static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void io_wait(void) { outb(0x80, 0); }
static inline void cli(void) { __asm__ volatile("cli"); }
static inline void hlt(void) { __asm__ volatile("hlt"); }
static inline u32 read_cr0(void) { u32 v; __asm__ volatile("mov %%cr0,%0" : "=r"(v)); return v; }
static inline void write_cr0(u32 v) { __asm__ volatile("mov %0,%%cr0" :: "r"(v)); }
static inline u32 read_cr2(void) { u32 v; __asm__ volatile("mov %%cr2,%0" : "=r"(v)); return v; }
static inline void write_cr3(u32 v) { __asm__ volatile("mov %0,%%cr3" :: "r"(v) : "memory"); }
static inline void invlpg(uptr a) { __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory"); }

/* Volatile access to physical/linear memory below the kernel (avoids the
 * compiler treating address 0, the real-mode IVT, as a null pointer). */
#define LAUNDER(a) __asm__("" : "+r"(a))
static inline u16 peek16(uptr a) { LAUNDER(a); return *(volatile u16 *)a; }
static inline u8 peek8(uptr a) { LAUNDER(a); return *(volatile u8 *)a; }
static inline u32 peek32(uptr a) { LAUNDER(a); return *(volatile u32 *)a; }
static inline void poke16(uptr a, u16 v) { LAUNDER(a); *(volatile u16 *)a = v; }
static inline void poke8(uptr a, u8 v) { LAUNDER(a); *(volatile u8 *)a = v; }
static inline void poke32(uptr a, u32 v) { LAUNDER(a); *(volatile u32 *)a = v; }
#endif
