/* SPDX-License-Identifier: GPL-2.0-or-later
 * Installing a device driver from a Windows 95/98 INF file into a win98rw
 * Windows directory: files are copied, the registry (SYSTEM.DAT) gets the
 * device's Enum key and driver key, SYSTEM.INI and the other INI files are
 * updated. Used by DRVINST.EXE and the control panel. */
#ifndef DRVINST_INSTALL_H
#define DRVINST_INSTALL_H
#include "inf.h"

struct drv_model {
    const char *mfg;            /* manufacturer name */
    const char *desc;           /* device description */
    const char *section;        /* install section */
    const char *const *ids;     /* hardware and compatible ids */
    int nids;
};

struct drv_ctx {
    const char *windir;         /* the Windows directory, with a trailing \ or / */
    struct inf *inf;
    int quiet;
    int missing;                /* source files not found */
    int copied;
    char sep;                   /* path separator for this system */
    const char *instance;       /* the device's Enum key below HKLM\Enum
                                 * (PCI\VEN_..\BUS_..), or 0: from the id */
    char dirbuf[8][260];        /* directory ids handed to the INF parser */
    /* during an install: the INFs named by Include and AlsoInstall, and
     * the sections of other INFs already run (Needs, AlsoInstall) */
    struct inf *inc[8];
    int ninc;
    struct { struct inf *inf; const char *sect; } done[32];
    int ndone;
    int restart;                /* the INF asked for a restart */
    unsigned rt_noted;          /* Visual C++ runtime DLLs already reported */
    int runtime_missing;        /* copied files that need one that is not there */
    int require_files;          /* do not save a replacement binding after a failed copy */
};

/* Opens the INF with the directory ids of ctx->windir. */
struct inf *drv_open(struct drv_ctx *c, const char *inf_path);
/* The models of the INF; *n gets their number. Free with free(). */
struct drv_model *drv_models(struct inf *inf, int *n);
/* The model for a hardware id (case-insensitive), the only model when
 * hwid is 0 and there is one, else 0. */
const struct drv_model *drv_find(struct drv_model *m, int n, const char *hwid);
/* Installs a model; returns 0 on success, else a message. *key gets the
 * driver key (e.g. "MEDIA\0000"). */
const char *drv_install(struct drv_ctx *c, const struct drv_model *m, const char *hwid,
                        char *key, int keycap);

/* Installs an install section that is not for a device (DefaultInstall);
 * returns 0 on success, else a message. */
const char *drv_install_section(struct drv_ctx *c, const char *section);

/* Removes a device's driver: the uninstall directives of its install
 * section, if the INF has them (UninstallFiles, CleanFiles, UninstallReg,
 * CleanReg, UninstallUpdateInis), then its driver key and Enum key.
 * dev is a hardware id or the device's key below HKLM\Enum. Returns 0 on
 * success, else a message. */
const char *drv_remove(struct drv_ctx *c, const char *dev);

/* The registry into reg.c's tree and back (common/regstore.h): under
 * win98rw the live one, elsewhere SYSTEM.DAT/USER.DAT in windir. */
int drv_reg_load(const char *windir);
int drv_reg_save(const char *windir);

/* Files: whole-file read and write, used for the INI files too. */
char *drv_read_file(const char *path, unsigned long *len);
int drv_write_file(const char *path, const char *data, unsigned long len);

#endif
