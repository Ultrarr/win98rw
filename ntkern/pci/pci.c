/* SPDX-License-Identifier: GPL-2.0-or-later
 * PCI.DLL (docs/cleanroom/gart.md): every export forwards to NTOSKRNL.EXE
 * (ntkern/ntoskrnl/pci.c); this is only its entry point, never called.
 * Our code. */
int __stdcall PciW98Entry(void *a, unsigned long b, void *c)
{
    (void)a; (void)b; (void)c;
    return 1;
}
