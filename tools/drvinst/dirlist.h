/* SPDX-License-Identifier: GPL-2.0-or-later
 * Listing a directory on the host and on win98rw (dirlist.c). */
#ifndef DRVINST_DIRLIST_H
#define DRVINST_DIRLIST_H
/* Calls fn for each entry but "." names, with its full path. */
void dir_list(const char *dir, void (*fn)(void *ctx, const char *path, const char *name, int isdir), void *ctx);
#endif
