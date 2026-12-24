/* The registry in a DLL that does not import ADVAPI32: the functions are
 * looked up when they are needed.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ADVREG_H
#define ADVREG_H
#include "mini.h"

struct reg {
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
    LONG (WINAPI *create)(HKEY, LPCSTR, PHKEY);
    LONG (WINAPI *query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
    LONG (WINAPI *set)(HKEY, LPCSTR, DWORD, DWORD, const BYTE *, DWORD);
    LONG (WINAPI *key)(HKEY, DWORD, LPSTR, DWORD);
    LONG (WINAPI *value)(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
    LONG (WINAPI *close)(HKEY);
};
/* 0: no registry. reg_find loads ADVAPI32 for good, reg_from takes the
 * module, which may be NULL. */
int reg_from(struct reg *r, HMODULE advapi32);
int reg_find(struct reg *r);
/* a value: its size, or -1 */
int reg_value(const struct reg *r, HKEY root, const char *key, const char *name, DWORD *type, void *out, DWORD n);
/* a string and the name of the i-th key in key: 0 if there is none */
int reg_text(const struct reg *r, HKEY root, const char *key, const char *name, char *out, DWORD n);
int reg_key(const struct reg *r, HKEY root, const char *key, DWORD i, char *out, DWORD n);
#endif
