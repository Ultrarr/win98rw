/* Paths and strings for our DLLs that handle files (SHELL32, COMDLG32),
 * next to mini.h. Paths are single-byte, as the code pages are.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PATH_H
#define PATH_H
#include "mini.h"

static inline int ieq(const char *a, const char *b) { return !stricmp_(a, b); }

static inline const char *strchr_(const char *s, int c)
{
    for (; *s; s++)
        if (*s == (char)c)
            return s;
    return NULL;
}

/* d += s, in n bytes */
static inline void scat(char *d, const char *s, unsigned n)
{
    unsigned l = strlen(d);
    if (l < n)
        strncpy_(d + l, s, n - l);
}

/* d = dir\name, in n bytes */
static inline void path_join(char *d, unsigned n, const char *dir, const char *name)
{
    unsigned l = strlen(dir);
    snprintf_(d, n, (l && dir[l - 1] == '\\') ? "%s%s" : "%s\\%s", dir, name);
}

/* the last '.' of the file name, NULL without one */
static inline const char *path_ext(const char *p)
{
    const char *e = NULL;
    for (p = path_base(p); *p; p++)
        if (*p == '.')
            e = p;
    return e;
}

/* "C:\a\b" becomes "C:\a", and that "C:\" */
static inline void path_up(char *p)
{
    char *b = (char *)path_base(p);
    if (b > p + 3)
        b[-1] = 0;
    else
        p[3] = 0;
}

/* "." and "..", which every folder has */
static inline int is_dots(const char *name) { return name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2])); }

static inline int has_wild(const char *p) { return strchr_(p, '*') || strchr_(p, '?'); }

static inline int is_dir(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
#endif
