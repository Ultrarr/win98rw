/* SPDX-License-Identifier: GPL-2.0-or-later
 * Where programs that edit the registry tree of reg.c (DRVINST, the
 * control panel) load it from and save it to. There is one registry:
 *   - under win98rw, the live registry in the kernel (through ADVAPI32):
 *     load takes a snapshot of it, save writes back what changed with
 *     Reg*A calls, so VxDs and programs see the change at once;
 *   - elsewhere (the host build that makes the test images, tests), the
 *     files SYSTEM.DAT and USER.DAT in the Windows directory.
 * SYSTEM.REG (REGEDIT4 text) is only an import: when it is there it is
 * read under the hives (their values win) and removed once the hives
 * have been saved. */
#ifndef COMMON_REGSTORE_H
#define COMMON_REGSTORE_H

/* windir ends with a separator. 1 loaded, 0 nothing there (an empty
 * registry), -1 something could not be read (what could is loaded). */
int regstore_load(const char *windir);
/* 0 or -1 */
int regstore_save(const char *windir);
/* 1 when load used the kernel's live registry */
int regstore_live(void);
#endif
