/* SPDX-License-Identifier: GPL-2.0-or-later
 * INIT: a function of the kernel that runs only until VM 1 starts. Its
 * memory is freed then (mm_init_free in kernel/mm.c), so nothing that stays
 * may call it or keep its address: tools/kerninit.py checks the linked kernel.
 * INITBSS: zeroed data only such functions use. Both are empty in the
 * Win32 programs that share these files. */
#ifndef COMMON_INIT_H
#define COMMON_INIT_H
#ifdef __ELF__
#define INIT __attribute__((section(".init.text"), cold))
#define INITBSS __attribute__((section(".bss.init")))
#else
#define INIT
#define INITBSS
#endif
#endif
