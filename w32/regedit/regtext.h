/* .REG files (REGEDIT4): import and export through the Win32 registry API.
 * Used by REGEDIT.EXE.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef REGTEXT_H
#define REGTEXT_H
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* "HKEY_LOCAL_MACHINE\Software" -> HKLM and the rest after the root;
 * short forms (HKLM, HKCU, ...) work too. NULL root if unknown. */
HKEY rt_root(const char *path, const char **rest);
const char *rt_root_name(HKEY root);

struct rt_out {
    void (*write)(void *ctx, const char *s, unsigned n);
    void *ctx;
};

/* Imports text (n bytes). Returns the number of errors; *line is the first
 * line with an error (0 if none). */
int rt_import(const char *text, unsigned n, unsigned *line);
/* Exports a key with its subkeys ("REGEDIT4" header first if header). */
LONG rt_export(const char *path, struct rt_out *o, int header);
/* One value in .REG syntax ("name"=data) for listings. */
void rt_format_value(const char *name, DWORD type, const BYTE *data, DWORD len, struct rt_out *o);
#endif
