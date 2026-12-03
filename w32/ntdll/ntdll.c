/* NTDLL.DLL for win98rw. Windows 98 ships a small NTDLL.DLL so that
 * programs built for both Windows lines can load: the few Rtl functions
 * they take from it are the ones KERNEL32 already has. Windows Installer's
 * and the VC++ redistributable's ADVPACK.DLL import RtlUnwind from here.
 * The memory functions are the documented RtlXxxMemory; RtlUnwind is
 * forwarded to KERNEL32 in ntdll.def.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"

#pragma GCC diagnostic ignored "-Wunused-parameter"

void WINAPI NtRtlZeroMemory(void *d, SIZE_T n) __asm__("_RtlZeroMemory@8");
void WINAPI NtRtlZeroMemory(void *d, SIZE_T n)
{
    unsigned char *p = d;
    while (n--) *p++ = 0;
}
void WINAPI NtRtlFillMemory(void *d, SIZE_T n, BYTE v) __asm__("_RtlFillMemory@12");
void WINAPI NtRtlFillMemory(void *d, SIZE_T n, BYTE v)
{
    unsigned char *p = d;
    while (n--) *p++ = v;
}
void WINAPI NtRtlMoveMemory(void *d, const void *s, SIZE_T n) __asm__("_RtlMoveMemory@12");
void WINAPI NtRtlMoveMemory(void *d, const void *s, SIZE_T n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
