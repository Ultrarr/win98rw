/* SPDX-License-Identifier: GPL-2.0-or-later
 * NTKERN.VXD's PE loader as NTOSKRNL.EXE sees it (docs/WDM.md). Compiled
 * into the VxD (i686-elf) and NTOSKRNL.EXE (mingw): integers and pointers
 * only, cdecl. Our design. */
#ifndef NTKERN_H
#define NTKERN_H
#include <stdint.h>

struct ntk_module {
    struct ntk_module *next;
    char name[32];                  /* upper case, without a directory */
    uint32_t base, size, entry, refs;
    uint32_t flags;                 /* NTOSKRNL's: NTKM_* */
    void *driver;                   /* the DRIVER_OBJECT of a driver, NTOSKRNL's */
};

struct ntk_loader {
    struct ntk_module *(*load)(const char *name);          /* with its imports */
    struct ntk_module *(*find)(const char *name);          /* loaded already, else 0 */
    struct ntk_module *(*at)(uint32_t addr);               /* the module holding addr */
    struct ntk_module *(*first)(void);
    uint32_t (*export)(struct ntk_module *m, const char *name);   /* name < 65536: ordinal */
    /* gives back a load. A module that nobody needs any more goes if
     * may_go says so, and gives back its imports the same way. */
    void (*unload)(struct ntk_module *m, int (*may_go)(struct ntk_module *m));
};

#endif
