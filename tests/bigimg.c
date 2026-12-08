/* BIGIMG.EXE - a program whose image cannot fit: 1.75 GB of zeros in its
 * .bss, more than the memory and any swap file. KERNEL32's loader finds no
 * memory for it, the process ends with STATUS_NO_MEMORY and the shell says
 * that memory is short (shell.c test steps 7-8). It never runs.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static char huge[0x70000000];

void __stdcall start(void)
{
    huge[0] = 1;
    ExitProcess((UINT)huge[sizeof huge - 1]);
}
