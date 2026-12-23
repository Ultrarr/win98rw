/* Files a system DLL is about to read for a program, brought into the disk
 * cache first while others may run (KERNEL32's W98RW_FileAhead and
 * W98RW_LoadAhead; docs/cleanroom/disk.md, "Waiting for the disk without
 * stopping the others"). Only where the exported function was called by the
 * program's own code, DLL_WAITS() at its entry, and nothing shared is held
 * or half changed: other threads run, and the calling one may be ended.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AHEAD_H
#define AHEAD_H

#define DLL_WAITS() ((u32)__builtin_return_address(0) < 0xB8000000u)
#define AHEAD_WHOLE 0x40000             /* our choice: a file read whole, at most this much of it */

/* n bytes of the file from pos on */
static __attribute__((unused, noinline)) void file_ahead(int wait, const char *path, DWORD pos, DWORD n)
{
    static void (WINAPI *f)(const char *, DWORD, DWORD);
    if (!wait || !path)
        return;
    if (!f)
        f = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_FileAhead");
    if (f)
        f(path, pos, n < AHEAD_WHOLE ? n : AHEAD_WHOLE);
}

/* what LoadLibrary reads of a DLL that is not loaded yet */
static __attribute__((unused, noinline)) void load_ahead(int wait, const char *name)
{
    static void (WINAPI *f)(const char *);
    if (!wait)
        return;
    if (!f)
        f = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_LoadAhead");
    if (f)
        f(name);
}

/* the file of a private driver (drvmod.h), whole */
static __attribute__((unused, noinline)) void driver_ahead(const char *file)
{
    static void (WINAPI *f)(const char *);
    if (!f)
        f = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_DriverAhead");
    if (f)
        f(file);
}

/* pages of this DLL's code or data from the one that holds p on: they are in memory
 * afterwards. A function that goes on where no wait is possible need not
 * read them there. */
static __attribute__((unused, noinline)) void code_ahead(const void *p, DWORD pages)
{
    static void (WINAPI *f)(const void *, DWORD);
    if (!f)
        f = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_CodeAhead");
    if (f)
        f(p, pages);
}
#endif
