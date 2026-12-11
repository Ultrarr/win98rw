/* Port I/O for the system DLLs that drive hardware themselves (GDI32's
 * chip drivers, WINMM's sound cards): the Win32 client runs with IOPL 3.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PORTIO_H
#define PORTIO_H

static inline void outb(unsigned short p, unsigned char v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outw(unsigned short p, unsigned short v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outl(unsigned short p, unsigned v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
static inline unsigned char inb(unsigned short p) { unsigned char v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline unsigned short inw(unsigned short p) { unsigned short v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline unsigned inl(unsigned short p) { unsigned v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }

#endif
