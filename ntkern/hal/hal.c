/* SPDX-License-Identifier: GPL-2.0-or-later
 * HAL.DLL (docs/WDM.md): every export forwards to NTOSKRNL.EXE, which
 * holds the code (ntkern/ntoskrnl/hal.c); this is only its entry point,
 * never called. Our code. */
int __stdcall HalW98Entry(void *a, unsigned long b, void *c)
{
    (void)a; (void)b; (void)c;
    return 1;
}
