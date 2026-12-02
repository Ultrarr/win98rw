/* SPDX-License-Identifier: GPL-2.0-or-later
 * DRVINST - installs a device driver from a Windows 95/98 INF file.
 *
 *   DRVINST [/L] [/Q] [/T] [/D windir] file.INF [hardware-id]
 *   DRVINST [/Q] [/D windir] /S section file.INF
 *
 *   /L  lists the devices of the INF and their hardware ids
 *   /D  the Windows directory (default: the directory of DRVINST itself,
 *       where W98RW.SYS, SYSTEM.INI and SYSTEM.DAT live)
 *   /Q  quiet
 *   /T  test mode: checks the result and prints DRVINST: PASS (also to
 *       the QEMU debug console)
 *   /S  installs an install section that is not for a device, such as
 *       DefaultInstall (what InstallHinfSection does on Windows 98)
 * Without a hardware id the INF must describe one device. Exit code 0 on
 * success, 1 on errors, 2 when source files were missing. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "install.h"
#include "../../common/reg.h"

static int testmode;

static void result(const char *s)
{
    printf("%s\n", s);
#if defined(_WIN32) && defined(__i386__)
    if (testmode) {
        for (const char *p = s; *p; p++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
        __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\r'));
        __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
    }
#endif
}

static int usage(void)
{
    printf("Usage: DRVINST [/L] [/Q] [/T] [/D windir] file.INF [hardware-id]\n"
           "       DRVINST [/Q] [/D windir] /S section file.INF\n");
    return 1;
}

int main(int argc, char **argv)
{
    int list = 0, quiet = 0;
    const char *inf_path = 0, *hwid = 0, *dir = 0, *section = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if ((a[0] == '/' || a[0] == '-') && a[1] && !a[2]) {
            switch (a[1] | 0x20) {
            case 'l': list = 1; break;
            case 'q': quiet = 1; break;
            case 't': testmode = 1; break;
            case 'd': if (++i >= argc) return usage(); dir = argv[i]; break;
            case 's': if (++i >= argc) return usage(); section = argv[i]; break;
            default: return usage();
            }
        } else if (!inf_path)
            inf_path = a;
        else if (!hwid)
            hwid = a;
        else
            return usage();
    }
    if (!inf_path)
        return usage();

    struct drv_ctx c;
    memset(&c, 0, sizeof c);
#ifdef _WIN32
    c.sep = '\\';
#else
    c.sep = '/';
#endif
    char windir[260];
    if (!dir) {                 /* the directory of the program */
        snprintf(windir, sizeof windir, "%s", argv[0]);
        char *s = strrchr(windir, '\\'), *s2 = strrchr(windir, '/');
        if (s2 > s)
            s = s2;
        if (!s && windir[0] && windir[1] == ':')
            s = windir + 1;
        if (s)
            s[1] = 0;
        else
            windir[0] = 0;
    } else {
        size_t n = strlen(dir);
        snprintf(windir, sizeof windir, "%s%s", dir,
                 n && dir[n - 1] != '\\' && dir[n - 1] != '/' && dir[n - 1] != ':' ? (c.sep == '\\' ? "\\" : "/") : "");
    }
    c.windir = windir;
    c.quiet = quiet;

    struct inf *inf = drv_open(&c, inf_path);
    if (!inf) {
        printf("Cannot read %s\n", inf_path);
        return 1;
    }
    if (section) {
        const char *err = drv_install_section(&c, section);
        if (err)
            printf("Error: %s\n", err);
        else if (!quiet)
            printf("Installed: [%s], %d file(s) copied%s\n", section, c.copied, c.missing ? ", some files missing" : "");
        inf_free(inf);
        return err ? 1 : c.missing ? 2 : 0;
    }
    int n;
    struct drv_model *m = drv_models(inf, &n);
    if (list) {
        const char *cls = inf_value(inf, "Version", "Class");
        printf("Class %s, %d device(s)\n", cls ? cls : "?", n);
        for (int i = 0; i < n; i++) {
            printf("  %s: %s [%s]", m[i].mfg, m[i].desc, m[i].section);
            for (int k = 0; k < m[i].nids; k++)
                printf(" %s", m[i].ids[k]);
            printf("\n");
        }
        free(m);
        inf_free(inf);
        return 0;
    }
    const struct drv_model *mod = drv_find(m, n, hwid);
    if (!mod) {
        if (hwid)
            printf("No device with id %s in this INF; DRVINST /L lists them\n", hwid);
        else
            printf("The INF has %d devices: give a hardware id (DRVINST /L lists them)\n", n);
        free(m);
        inf_free(inf);
        return 1;
    }
    char key[120];
    const char *err = drv_install(&c, mod, hwid, key, sizeof key);
    int rc = 0;
    if (err) {
        printf("Error: %s\n", err);
        rc = 1;
    } else {
        printf("Installed: driver key %s, %d file(s) copied%s\n", key, c.copied,
               c.missing ? ", some files missing" : "");
        if (c.missing)
            rc = 2;
    }
    if (testmode) {
        /* read the registry back and look for the device's driver */
        int ok = !err && drv_reg_load(windir) == 1;
        char ep[200];
        const char *id = hwid ? hwid : mod->ids[0];
        snprintf(ep, sizeof ep, strchr(id, '\\') ? "HKLM\\Enum\\%s\\0000" : "HKLM\\Enum\\ROOT\\%s\\0000", id);
        const char *drv = reg_str(reg_open_path(ep, 0), "Driver");
        ok = ok && drv && !cfg_stricmp(drv, key);
        char b[200];
        snprintf(b, sizeof b, "DRVINST: %s (%s -> %s)", ok ? "PASS" : "FAIL", id, drv ? drv : "none");
        result(b);
        if (!ok)
            rc = 1;
    }
    free(m);
    inf_free(inf);
    return rc;
}
