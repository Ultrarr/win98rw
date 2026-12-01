/* SHELL32.DLL for win98rw: internal declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SHELL_H
#define SHELL_H
#define _SHELL32_
#include "../lib/mini.h"
#include <shellapi.h>
#include <shlobj.h>

extern HINSTANCE shell_inst;

static inline int strncmp_i(const char *a, const char *b, unsigned n)
{
    for (; n; n--, a++, b++) {
        int x = (u8)*a, y = (u8)*b;
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y || !x)
            return x - y;
    }
    return 0;
}
static inline const char *strchr_(const char *s, int c)
{
    for (; *s; s++)
        if (*s == (char)c)
            return s;
    return NULL;
}

LPITEMIDLIST pidl_of_path(const char *path);
int is_dir_(const char *p);

/* the shell's own icons (fileinfo.c): folder, document, program, drive */
enum { SI_DOC, SI_FOLDER, SI_PROGRAM, SI_DRIVE, SI_FLOPPY, SI_N };
HICON shell_icon(int which, int small);

/* resources (shell32.rc) */
#define IDD_BROWSE      100
#define IDC_BR_TITLE    101
#define IDC_BR_PATH     102
#define IDC_BR_LIST     103
#define IDC_BR_DRIVES   104
#endif
