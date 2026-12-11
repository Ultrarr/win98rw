/* The kernel's vendor API (INT 2Fh AX=168Ah "W98RW", docs/STRUCTURE.md)
 * for the system DLLs and test programs that call it themselves; each
 * links its own copy of vendor.c. KERNEL32 keeps an entry of its own
 * (kernel32/proc.c): its calls also pass EDI and may switch threads.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VENDOR_H
#define VENDOR_H

/* 1 with our kernel under us, 0 on another DPMI host */
int vendor_have(void);

/* Function fn with EBX, ECX, EDX (NULL: 0; the pointed-to values are
 * updated from the call) and ESI. Returns the call's EAX, which is 0 for
 * success; 1 without the kernel. */
unsigned vendor(unsigned fn, unsigned *ebx, unsigned *ecx, unsigned *edx, unsigned esi);

#endif
