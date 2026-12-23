/* SPDX-License-Identifier: GPL-2.0-or-later
 * DRVINST - installs a device driver from a Windows 95/98 INF file.
 *
 *   DRVINST [/L] [/Q] [/T] [/D windir] [/I device] [/M section] file.INF [hardware-id]
 *   DRVINST [/Q] [/D windir] /S section file.INF
 *   DRVINST /F [/A] [/C] [/Q] [/T] [/D windir] [/H device ...] [pack]
 *   DRVINST /X pack
 *   DRVINST [/Q] [/D windir] /R device
 *
 *   /L  lists the devices of the INF and their hardware ids
 *   /D  the Windows directory (default: the directory of DRVINST itself,
 *       where W98RW.SYS, SYSTEM.INI and SYSTEM.DAT live)
 *   /Q  quiet
 *   /T  test mode: checks the result and prints DRVINST: PASS (also to
 *       the QEMU debug console)
 *   /I  installs for this device (its key below HKLM\Enum, such as
 *       PCI\VEN_1002&DEV_4C4D\BUS_01&DEV_00&FUNC_00) instead of the node
 *       the hardware id names (SETUPX's DiInstallDevice uses it)
 *   /M  takes the model whose install section this is (the INF may give
 *       one hardware id to several models)
 *   /S  installs an install section that is not for a device, such as
 *       DefaultInstall (what InstallHinfSection does on Windows 98)
 *   /F  finds drivers in a driver pack (default C:\DRIVERS) for this
 *       computer's devices and lists them (docs/DRIVERPACK.md)
 *   /A  with /F: installs the best driver of each device that has none
 *   /C  with /F: only the functions of a card that its driver made
 *       devices for. An install of a card's driver leaves this for the
 *       next start (RunOnce)
 *   /H  with /F: a device of its own instead of this computer's
 *       (PCI:vvvv:dddd[:ssssssss[:rr[:cccccc]]] or a PnP id such as
 *       *PNPB003); may be given more than once
 *   /X  makes the pack's index, DRVINDEX.TXT, again
 *   /R  removes a device's driver (a hardware id, or the device's key
 *       below HKLM\Enum such as PCI\VEN_1274&DEV_1371\BUS_00&DEV_05&FUNC_00),
 *       with the uninstall directives of its INF if it has them
 * Without a hardware id the INF must describe one device. Exit code 0 on
 * success, 1 on errors, 2 when source files were missing. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "install.h"
#include "match.h"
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
    printf("Usage: DRVINST [/L] [/Q] [/T] [/D windir] [/I device] [/M section] file.INF [hardware-id]\n"
           "       DRVINST [/Q] [/D windir] /S section file.INF\n"
           "       DRVINST /F [/A] [/C] [/Q] [/T] [/D windir] [/H device ...] [pack]\n"
           "       DRVINST /X pack\n"
           "       DRVINST [/Q] [/D windir] /R device\n");
    return 1;
}

#define MAXDEV 64

/* /F: devices, their drivers in the pack, and with /A the install.
 * Test mode (/T) checks what the CI's test pack (tests/drivers/pack) is
 * made to show on QEMU's i440FX machine; see find_test. */
static int find_test(struct hw_dev *d, int n, const char *windir, int installed);

static int find(struct drv_ctx *c, const char *pack, const char **given, int ngiven, int all, int children)
{
    static struct hw_dev d[MAXDEV];
    int n = 0, before = 0, passes = 0, found = 0, done = 0, failed = 0;
again:
    n = 0;
    for (int i = 0; i < ngiven && n < MAXDEV; i++)
        if (hw_from_text(&d[n], given[i]) == 0)
            n++;
        else
            printf("Not a device: %s\n", given[i]);
    if (!ngiven)
        n = children ? hw_scan_children(d, MAXDEV) : hw_scan(d, MAXDEV);
    if (drv_reg_load(c->windir) < 0)
        printf("Warning: part of the registry could not be read\n");
    hw_read_drivers(d, n);
    int lines = drvpack_match(pack, d, n);
    if (lines < 0) {
        printf("No driver pack in %s (DRVINDEX.TXT cannot be read or made)\n", pack);
        return 1;
    }
    printf("%d device(s), driver pack %s\n", n, pack);
    found = failed = 0;
    before = done;
    for (int i = 0; i < n; i++) {
        printf("%s\n  %s\n", d[i].what, d[i].instance);
        if (d[i].driver[0])
            printf("  installed driver: %s\n", d[i].driver);
        if (!d[i].ncand) {
            printf("  no driver in the pack\n");
            continue;
        }
        found++;
        for (int k = 0; k < d[i].ncand; k++) {
            const struct hw_match *m = &d[i].cand[k];
            printf("  %c %s [%s] %s, %s (rank %04X", k ? ' ' : '*', m->desc, m->cls, m->inf, m->id, m->rank);
            if (m->date)
                printf(", %lu", m->date);
            printf(")\n");
        }
        if (!all || d[i].driver[0])
            continue;
        char key[120];
        const char *err = drvpack_install(c, pack, &d[i], 0, key, sizeof key);
        if (err) {
            printf("  not installed: %s\n", err);
            failed++;
        } else {
            printf("  installed: driver key %s, %d file(s) copied%s\n", key, c->copied,
                   c->missing ? ", some files missing" : "");
            done++;
        }
    }
    /* a function that was just started may have functions of its own */
    if (children && all && done > before && passes++ < 4)
        goto again;
    printf("Drivers found for %d of %d device(s)", found, n);
    if (all)
        printf(", %d installed%s", done, failed ? ", some failed" : "");
    printf("\n");
    if (testmode)
        return find_test(d, n, c->windir, done);
    return failed ? 1 : 0;
}

/* The CI's test pack on QEMU (tests/drivers/pack/README.TXT): the host
 * bridge 8086:1237 has a model for its exact id in one INF and a newer
 * one for its class code in another; the PCI-to-ISA bridge 8086:7000 has
 * the same id in two INFs of different dates; the newer one's file is
 * compressed (SZDD). */
static int find_test(struct hw_dev *d, int n, const char *windir, int installed)
{
    const struct hw_dev *hb = 0, *isa = 0;
    for (int i = 0; i < n; i++) {
        if (!cfg_strnicmp(d[i].ids[d[i].nhw ? d[i].nhw - 1 : 0], "PCI\\VEN_8086&DEV_1237", 21))
            hb = &d[i];
        if (!cfg_strnicmp(d[i].ids[d[i].nhw ? d[i].nhw - 1 : 0], "PCI\\VEN_8086&DEV_7000", 21))
            isa = &d[i];
    }
    const char *why = 0;
    if (!hb || !isa)
        why = "the i440FX host bridge or PIIX3 not found";
    else if (hb->ncand < 2 || cfg_stricmp(hb->cand[0].section, "Exact") || cfg_stricmp(hb->cand[1].section, "ByClass"))
        why = "host bridge: the exact id must win over the newer class code match";
    else if (isa->ncand < 2 || cfg_stricmp(isa->cand[0].section, "Newer") || cfg_stricmp(isa->cand[1].section, "Older"))
        why = "PCI-to-ISA bridge: the newer driver must win";
    else if (installed < 2)
        why = "the drivers were not installed";
    else {
        char p[300];
#ifdef _WIN32
        snprintf(p, sizeof p, "%sSYSTEM\\PACKTEST.TXT", windir);
#else
        snprintf(p, sizeof p, "%sSYSTEM/PACKTEST.TXT", windir);
#endif
        unsigned long len = 0;
        char *t = drv_read_file(p, &len);
        if (!t || len < 40 || !strstr(t, "win98rw driver pack test file, expanded from SZDD"))
            why = "PACKTEST.TXT was not expanded";
        free(t);
        if (!why && (drv_reg_load(windir) != 1 ||
                     !reg_str(reg_open_path("HKLM\\Enum", 0) ? reg_open(reg_open_path("HKLM\\Enum", 0), hb->instance, 0) : 0, "Driver")))
            why = "no Driver= in the host bridge's Enum key";
    }
    char b[200];
    snprintf(b, sizeof b, "DRVFIND: %s%s%s", why ? "FAIL (" : "PASS", why ? why : "", why ? ")" : "");
    result(b);
    return why ? 1 : 0;
}

int main(int argc, char **argv)
{
    int list = 0, quiet = 0, findm = 0, all = 0, children = 0, reindex = 0, ngiven = 0, removem = 0;
    const char *inf_path = 0, *hwid = 0, *dir = 0, *section = 0, *given[16], *inst = 0, *model = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if ((a[0] == '/' || a[0] == '-') && a[1] && !a[2]) {
            switch (a[1] | 0x20) {
            case 'l': list = 1; break;
            case 'q': quiet = 1; break;
            case 't': testmode = 1; break;
            case 'd': if (++i >= argc) return usage(); dir = argv[i]; break;
            case 's': if (++i >= argc) return usage(); section = argv[i]; break;
            case 'i': if (++i >= argc) return usage(); inst = argv[i]; break;
            case 'm': if (++i >= argc) return usage(); model = argv[i]; break;
            case 'f': findm = 1; break;
            case 'a': all = 1; break;
            case 'c': children = 1; break;
            case 'x': reindex = 1; break;
            case 'r': removem = 1; break;
            case 'h':
                if (++i >= argc || ngiven >= 16) return usage();
                given[ngiven++] = argv[i];
                break;
            default: return usage();
            }
        } else if (!inf_path)
            inf_path = a;
        else if (!hwid)
            hwid = a;
        else
            return usage();
    }
    if (reindex) {
        if (!inf_path)
            return usage();
        int k = drvpack_index(inf_path, quiet);
        if (k < 0)
            printf("Cannot write the index in %s\n", inf_path);
        return k < 0;
    }
    if (!inf_path && !findm)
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
    c.instance = inst;
    if (removem) {
        const char *err = drv_remove(&c, inf_path);
        if (err)
            printf("Error: %s\n", err);
        else if (!quiet)
            printf("Removed: %s\n", inf_path);
        return err ? 1 : 0;
    }
    if (findm) {
        char pack[260];
        if (inf_path)
            snprintf(pack, sizeof pack, "%s", inf_path);
        else if (windir[0] && windir[1] == ':')        /* the pack is in \DRIVERS of the Windows drive */
            snprintf(pack, sizeof pack, "%.2s\\DRIVERS", windir);
        else
            snprintf(pack, sizeof pack, "DRIVERS");
        return find(&c, pack, given, ngiven, all, children);
    }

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
            printf("Installed: [%s], %d file(s) copied%s%s\n", section, c.copied, c.missing ? ", some files missing" : "",
                   c.restart ? "; restart to use it" : "");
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
    const struct drv_model *mod = 0;
    if (model) {                /* by install section, and the id if given */
        for (int i = 0; i < n && !mod; i++) {
            int idok = !hwid;
            for (int k = 0; k < m[i].nids && !idok; k++)
                idok = !cfg_stricmp(m[i].ids[k], hwid);
            if (idok && !cfg_stricmp(m[i].section, model))
                mod = &m[i];
        }
        if (!mod) {
            printf("No model with install section %s in this INF\n", model);
            free(m);
            inf_free(inf);
            return 1;
        }
    } else
        mod = drv_find(m, n, hwid);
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
