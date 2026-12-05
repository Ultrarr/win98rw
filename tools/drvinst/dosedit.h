/* SPDX-License-Identifier: GPL-2.0-or-later
 * INF directives that edit text files: UpdateIniFields, UpdateAutoBat
 * (AUTOEXEC.BAT) and UpdateCfgSys (CONFIG.SYS). Files are read and
 * written whole; a missing one is created. Each returns 0, or -1 when the
 * file cannot be written. */
#ifndef DRVINST_DOSEDIT_H
#define DRVINST_DOSEDIT_H

/* One line of an UpdateAutoBat or UpdateCfgSys section: its key and up to
 * four fields (0 when missing). */
struct dos_entry {
    const char *key, *a, *b, *c, *d;
};

/* ini-file,ini-section,profile-name,old-field,new-field,flags */
int dos_ini_fields(const char *path, const char *sec, const char *key, const char *old,
                   const char *nw, int flags);
int dos_autobat(const char *path, const struct dos_entry *e, int n);
/* dosdir: the Windows directory as DOS sees it ("C:\WINDOWS\"), for
 * DevAddDev drivers given without a path */
int dos_cfgsys(const char *path, const struct dos_entry *e, int n, const char *dosdir);

#endif
