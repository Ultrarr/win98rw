/* What APIPROBE's parts share (apiprobe.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <stddef.h>

void *memset(void *d, int c, size_t n);
void __cdecl say(const char *fmt, ...);     /* a line of the log, checked with /C */
/* the last error after a call, "-" when it was not set. Never next to a call
 * in the arguments of one say(): their order is the compiler's */
const char *err(void);
/* path, a file on C:, on the drive of /D:x. Good until four more calls */
const char *path_on(const char *path);
extern char drive;
#define CLR SetLastError(0x5A5A)

void drives(void);                          /* drives.c */
void shares(const char *me);                 /* files.c */
void attrs(void);
void views(void);
void metafiles(void);
void mfpens(void);                          /* mfpen.c */
void locks(const char *me);                 /* locks.c */
void lockbox(void);
void lock_kid(const char *cmd);
void masks_group(void);                    /* masks.c */
void times(void);                           /* times.c */
void protect(void);                         /* protect.c */
void owner(const char *me);                 /* owner.c */
void icons_child(void);
void subst(void);                           /* subst.c */
void levels(const char *me);                /* levels.c */
void fatal(void);
void user(const char *me, const char *only, int pics);     /* user.c */
void victim(int how);
void events(const char *only);               /* events.c */
void classes(void);                         /* classes.c */
void spooler(void);                         /* nodev.c */
void printer(void);
void modem(void);
void nodev_fault(EXCEPTION_POINTERS *e);
void bounds(void);                          /* pictures.c */
void pics(void);
void dclife(void);
void mfrecords(void);                         /* records.c */
void clipb(void);                           /* clipb.c */
void icons(void);                           /* icons.c */
