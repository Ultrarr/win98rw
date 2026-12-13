/* Private shared drivers, built together with GDI32 and WINMM.
 * Bump the respective entry name for incompatible interface changes.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DRVMOD_H
#define DRVMOD_H

static inline const void *load_driver(const char *file, const char *entry,
                                      const void *host, void *request)
{
    typedef const void *(WINAPI *load_fn)(const char *, const char *, const void *, void *);
    load_fn load = (load_fn)(void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_LoadDriver");
    return load ? load(file, entry, host, request) : NULL;
}
#endif
