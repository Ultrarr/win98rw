/* SPDX-License-Identifier: GPL-2.0-or-later
 * The entries of a directory, in name order on the host (so the build
 * makes the same index each time) and in directory order on win98rw
 * (FindFirstFileA: win98rw's MSVCRT has no _findfirst). Kept apart from
 * match.c because <windows.h> and common/reg.h both define REG_SZ. */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "dirlist.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
static int byname(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
#endif

void dir_list(const char *dir, void (*fn)(void *ctx, const char *path, const char *name, int isdir), void *ctx)
{
    char p[400];
    size_t n = strlen(dir);
    const char *sep = n && (dir[n - 1] == '\\' || dir[n - 1] == '/') ? "" :
#ifdef _WIN32
        "\\";
#else
        "/";
#endif
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    snprintf(p, sizeof p, "%s%s*.*", dir, sep);
    HANDLE h = FindFirstFileA(p, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if (fd.cFileName[0] == '.')
            continue;
        snprintf(p, sizeof p, "%s%s%s", dir, sep, fd.cFileName);
        fn(ctx, p, fd.cFileName, !!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *e;
    char **names = 0;
    int nn = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        names = realloc(names, (size_t)(nn + 1) * sizeof *names);
        names[nn++] = strdup(e->d_name);
    }
    closedir(d);
    if (nn)
        qsort(names, (size_t)nn, sizeof *names, byname);
    for (int i = 0; i < nn; i++) {
        struct stat st;
        snprintf(p, sizeof p, "%s%s%s", dir, sep, names[i]);
        fn(ctx, p, names[i], !stat(p, &st) && S_ISDIR(st.st_mode));
        free(names[i]);
    }
    free(names);
#endif
}
