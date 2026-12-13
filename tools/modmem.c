/* QEMU only. Run from SHELL.INI with debugcon and isa-debug-exit.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static void out(unsigned char b)
{
    __asm__ volatile ("outb %0,$0xe9" : : "a"(b));
}

static void str(const char *p)
{
    while (*p)
        out(*p++);
}

static void num(DWORD n)
{
    if (n >= 10)
        num(n / 10);
    out('0' + n % 10);
}

static void readmem(const char *s)
{
    MEMORYSTATUS m;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    str("\nMODMEM ");
    str(s);
    str(" total=");
    num(m.dwTotalPhys / 1024);
    str(" free=");
    num(m.dwAvailPhys / 1024);
    str(" used=");
    num((m.dwTotalPhys - m.dwAvailPhys) / 1024);
    str("\n");
}

void entry(void)
{
    Sleep(10000);
    readmem("desktop");
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    UINT (WINAPI *count)(void) = (void *)GetProcAddress(mm, "waveOutGetNumDevs");
    if (count) {
        UINT n = count();
        str("\nMODAUDIO devices=");
        num(n);
        str("\n");
        Sleep(2000);
        readmem("wave");
    } else
        str("PROBE FAILED\n");
    __asm__ volatile ("outl %0,$0xf4" : : "a"(0));
    ExitProcess(0);
}
